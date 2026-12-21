#include <Arduino.h>
#include <M5Cardputer.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "AppLifecycle.h"
#include "ArticleCache.h"
#include "ArticleTextLayout.h"
#include "ClockManager.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "FeedRefreshClient.h"
#include "KeyboardManager.h"
#include "NetworkManager.h"
#include "OpmlParser.h"
#include "RemoteCastServer.h"
#include "RssConfigStore.h"
#include "RssReaderModel.h"
#include "RssReaderRenderer.h"
#include "SdRssFileSystem.h"
#include "StorageManager.h"

using namespace cardputer_os;

namespace {

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
KeyboardManager gKeyboard;
NetworkManager gNetwork;
RemoteCastServer gRemoteCast;
ClockManager gClock;
DisplayProfile gProfile;
rss_reader::RssReaderModel gModel;
rss_reader::SdRssFileSystem gRssFileSystem(gStorage);
rss_reader::RssConfigStore gRssStore(gRssFileSystem);
rss_reader::FeedCacheStore gCacheStore(gRssFileSystem);
rss_reader::FeedRefreshJob gRefreshJobs[rss_reader::kRssMaxFeeds];
rss_reader::FeedRefreshResult gRefreshResult;
rss_reader::CachedArticle gLoadedArticle;

bool gInternalDirty = true;
bool gExternalDirty = true;
bool gInternalArticleDirty = false;
bool gExternalArticleDirty = false;
bool gRefreshActive = false;
size_t gRefreshIndex = 0;
size_t gRefreshTotal = 0;
size_t gRefreshFailures = 0;
char gLastRefreshFailure[64] = {0};
uint32_t gLastNetworkRevision = 0;
uint64_t gLastContentLoadAttemptId = 0;
uint32_t gLastCastAttemptMs = 0;
uint32_t gLastCastClientCount = 0;
bool gCastStartFailed = false;
NetworkState gLastNetState = NetworkState::Disabled;

rss_reader::InputEvent convertKeyEvent(const KeyEvent& event) {
    rss_reader::InputEvent converted{};
    converted.ch = event.ch;
    converted.fn = event.fn;
    converted.ctrl = event.ctrl;
    converted.shift = event.shift;
    converted.isRepeat = event.isRepeat;
    switch (event.action) {
        case KeyAction::None: converted.action = rss_reader::InputAction::None; break;
        case KeyAction::Char: converted.action = rss_reader::InputAction::Char; break;
        case KeyAction::Up: converted.action = rss_reader::InputAction::Up; break;
        case KeyAction::Down: converted.action = rss_reader::InputAction::Down; break;
        case KeyAction::Left: converted.action = rss_reader::InputAction::Left; break;
        case KeyAction::Right: converted.action = rss_reader::InputAction::Right; break;
        case KeyAction::Enter: converted.action = rss_reader::InputAction::Enter; break;
        case KeyAction::Back: converted.action = rss_reader::InputAction::Back; break;
        case KeyAction::Esc: converted.action = rss_reader::InputAction::Esc; break;
        case KeyAction::Tab: converted.action = rss_reader::InputAction::Tab; break;
    }
    return converted;
}

void bootLog(const char* step) {
    Serial.printf("[rss] boot %s heap=%u min=%u\n",
                  step ? step : "?",
                  static_cast<unsigned>(ESP.getFreeHeap()),
                  static_cast<unsigned>(ESP.getMinFreeHeap()));
    Serial.flush();
}

void setStatus(const char* prefix, const char* message, bool isError) {
    char status[80] = {0};
    std::snprintf(status, sizeof(status), "%s %s", prefix ? prefix : "",
                  message ? message : "");
    gModel.setStorageStatus(status, isError);
}

void markBothDirty() {
    gInternalDirty = true;
    gExternalDirty = true;
    gInternalArticleDirty = false;
    gExternalArticleDirty = false;
}

void loadConfiguration() {
    gModel.clearCatalog();
    const rss_reader::StoreError result = gRssStore.load(gModel.mutableCatalog());
    if (result == rss_reader::StoreError::Ok) {
        char message[64] = {0};
        std::snprintf(message, sizeof(message), "%u FEEDS LOADED",
                      static_cast<unsigned>(gModel.feedCount()));
        setStatus("[OK]", message, false);
        return;
    }

    if (result == rss_reader::StoreError::NotFound) {
        setStatus("[--]", "NO SAVED FEEDS - PRESS N", false);
    } else {
        const char* prefix = result == rss_reader::StoreError::NoSdCard ||
                                     result == rss_reader::StoreError::UsbOwned
                                 ? "[!]" : "[ERR]";
        setStatus(prefix, rss_reader::storeErrorMessage(result), true);
    }
}

void loadArticleIndex() {
    gModel.clearArticleSummaries();
    size_t count = 0;
    const rss_reader::StoreError result = gCacheStore.loadIndex(
        gModel.mutableArticleSummaries(), rss_reader::kRssMaxIndexArticles, count);
    if (result == rss_reader::StoreError::Ok) {
        gModel.setArticleSummaryCount(count);
    } else if (result != rss_reader::StoreError::NotFound &&
               result != rss_reader::StoreError::NoSdCard &&
               result != rss_reader::StoreError::UsbOwned) {
        setStatus("[ERR]", rss_reader::storeErrorMessage(result), true);
    }
}

bool saveArticleIndex(rss_reader::StoreError* error = nullptr) {
    const rss_reader::StoreError result = gCacheStore.saveIndex(
        gModel.articleSummaries(), gModel.articleCount());
    if (error) *error = result;
    if (result != rss_reader::StoreError::Ok) {
        setStatus("[ERR]", rss_reader::storeErrorMessage(result), true);
        return false;
    }
    return true;
}

void startNextRefresh() {
    if (!gRefreshActive) return;
    if (gRefreshIndex >= gRefreshTotal) {
        gRefreshActive = false;
        setStatus("[OK]", "REFRESH COMPLETE - CACHE READY", false);
        markBothDirty();
        return;
    }
    if (!gNetwork.connected()) {
        gRefreshActive = false;
        setStatus("[!]", "WI-FI OFFLINE - CACHED DATA KEPT", true);
        markBothDirty();
        return;
    }
    if (!rss_reader::feedRefreshStart(gRefreshJobs[gRefreshIndex])) {
        gRefreshActive = false;
        setStatus("[!]", "REFRESH QUEUE UNAVAILABLE", true);
        markBothDirty();
        return;
    }
    char status[80] = {0};
    std::snprintf(status, sizeof(status), "[>>] REFRESH %u/%u",
                  static_cast<unsigned>(gRefreshIndex + 1),
                  static_cast<unsigned>(gRefreshTotal));
    gModel.setStorageStatus(status, false);
    markBothDirty();
}

bool beginRefresh(bool allFeeds) {
    if (gRefreshActive) {
        setStatus("[!]", "REFRESH ALREADY RUNNING", true);
        return false;
    }
    if (gModel.feedCount() == 0) {
        setStatus("[--]", "NO FEEDS TO REFRESH", true);
        return false;
    }
    if (!gNetwork.connected()) {
        setStatus("[!]", "WI-FI OFFLINE - CACHED DATA ONLY", true);
        return false;
    }

    gRefreshTotal = 0;
    if (allFeeds) {
        for (size_t i = 0; i < gModel.feedCount() &&
                           gRefreshTotal < rss_reader::kRssMaxFeeds; ++i) {
            const rss_reader::Feed& feed = gModel.feed(i);
            rss_reader::FeedRefreshJob& job = gRefreshJobs[gRefreshTotal++];
            job.feedId = feed.id;
            std::snprintf(job.url, sizeof(job.url), "%s", feed.url);
        }
    } else {
        const rss_reader::Feed* feed = gModel.selectedFeedForRefresh();
        if (!feed) {
            setStatus("[!]", "NO FEED SELECTED", true);
            return false;
        }
        gRefreshJobs[0].feedId = feed->id;
        std::snprintf(gRefreshJobs[0].url, sizeof(gRefreshJobs[0].url), "%s", feed->url);
        gRefreshTotal = 1;
    }

    if (gRefreshTotal == 0) {
        setStatus("[--]", "NO FEEDS TO REFRESH", true);
        return false;
    }
    gRefreshActive = true;
    gRefreshIndex = 0;
    gRefreshFailures = 0;
    gLastRefreshFailure[0] = '\0';
    startNextRefresh();
    return true;
}

void applyRetrievedFeedTitle(const rss_reader::FeedRefreshResult& result) {
    if (result.feedTitle[0] == '\0') return;
    const rss_reader::Feed* feed = gModel.catalog().findFeed(result.feedId);
    if (!feed || !feed->autoName) return;
    char previousName[rss_reader::kRssMaxFeedName + 1] = {0};
    std::snprintf(previousName, sizeof(previousName), "%s", feed->name);
    if (!gModel.applyRetrievedTitle(result.feedId, result.feedTitle)) return;
    const rss_reader::StoreError saveResult = gRssStore.save(gModel.catalog());
    if (saveResult != rss_reader::StoreError::Ok) {
        gModel.restoreFeedName(result.feedId, previousName, true);
        setStatus("[ERR]", rss_reader::storeErrorMessage(saveResult), true);
    }
}

void updateArticleViewport() {
    if (gModel.screen() != rss_reader::Screen::ArticleReader) return;
    const rss_reader::ArticleTextViewport viewport =
        rss_reader::articleTextViewport(gDisplay.isExternalReady() || gRemoteCast.running(),
                                       gModel.articleTextScale());
    gModel.setArticleViewport(viewport.columns, viewport.rows);
}

void listOpmlDirectory() {
    if (gStorage.isUsbOwned()) {
        gModel.opmlListingFailed("SD IN USE BY USB");
        return;
    }
    if (!gStorage.isMounted() && !gRssFileSystem.tryMount()) {
        gModel.opmlListingFailed("SD CARD NOT MOUNTED");
        return;
    }

    size_t count = 0;
    bool truncated = false;
    const bool listed = gRssFileSystem.listDirectory(
        gModel.opmlDirectory(), ".opml", gModel.mutableOpmlEntries(),
        rss_reader::RssReaderModel::kMaxOpmlBrowserEntries, count, truncated);
    if (!listed) {
        gModel.opmlListingFailed("OPML DIRECTORY READ FAILED");
        return;
    }
    gModel.setOpmlBrowserEntries(count, truncated);
}

void openSelectedOpmlFile() {
    const char* path = gModel.opmlSourcePath();
    if (!path || path[0] == '\0') {
        gModel.opmlFileFailed("NO OPML FILE SELECTED");
        return;
    }
    if (gStorage.isUsbOwned()) {
        gModel.opmlFileFailed("SD IN USE BY USB");
        return;
    }
    if (!gStorage.isMounted() && !gRssFileSystem.tryMount()) {
        gModel.opmlFileFailed("SD CARD NOT MOUNTED");
        return;
    }

    char* xml = static_cast<char*>(
        std::malloc(rss_reader::kOpmlMaxFileBytes + 1));
    if (!xml) {
        gModel.opmlFileFailed("LOW MEMORY FOR OPML IMPORT");
        return;
    }

    size_t size = 0;
    bool tooLarge = false;
    const bool read = gRssFileSystem.readFile(
        path, xml, rss_reader::kOpmlMaxFileBytes, size, tooLarge);
    if (!read) {
        std::free(xml);
        gModel.opmlFileFailed(tooLarge ? "OPML FILE TOO LARGE"
                                      : "OPML FILE READ FAILED");
        return;
    }

    rss_reader::OpmlParseError parseError = rss_reader::OpmlParseError::None;
    const bool parsed = rss_reader::parseOpml(
        xml, size, gModel.catalog(), *gModel.mutableOpmlData(), parseError);
    std::free(xml);
    gModel.opmlParseCompleted(path, parsed ? rss_reader::OpmlParseError::None
                                           : parseError);
}

void ensureArticleContentLoaded() {
    if (gModel.screen() != rss_reader::Screen::ArticleReader) return;
    const rss_reader::ArticleSummary* summary = gModel.currentArticle();
    if (!summary || gModel.currentArticleContent()) return;
    if (gLastContentLoadAttemptId == summary->id) return;
    gLastContentLoadAttemptId = summary->id;

    const rss_reader::StoreError loadResult = gCacheStore.loadArticle(
        summary->feedId, summary->id, gLoadedArticle);
    if (loadResult == rss_reader::StoreError::Ok) {
        gModel.setCurrentArticleContent(gLoadedArticle);
        const rss_reader::StoreError readResult = gCacheStore.markRead(
            summary->feedId, summary->id, true);
        if (readResult == rss_reader::StoreError::Ok) {
            gModel.markArticleRead(summary->id, true);
            if (saveArticleIndex()) {
                setStatus("[OK]", "OFFLINE ARTICLE READY", false);
            }
        } else {
            setStatus("[ERR]", rss_reader::storeErrorMessage(readResult), true);
        }
    } else {
        setStatus("[!]", "NO CACHED ARTICLE BODY", true);
    }
    markBothDirty();
}

void handleRefreshResult(const rss_reader::FeedRefreshResult& result) {
    bool failed = !result.cachedOk || result.error != rss_reader::FeedRefreshError::None;
    if (result.networkOk) {
        applyRetrievedFeedTitle(result);
    }
    if (result.cachedOk) {
        gModel.upsertArticleSummaries(result.summaries, result.summaryCount);
        rss_reader::StoreError indexError = rss_reader::StoreError::Ok;
        const bool indexSaved = saveArticleIndex(&indexError);
        if (!indexSaved) {
            failed = true;
            std::snprintf(gLastRefreshFailure, sizeof(gLastRefreshFailure),
                          "INDEX: %s", rss_reader::storeErrorMessage(indexError));
        }
        // A previously absent body may now be available without leaving the
        // reader. Retry the cache load while the current article ID is retained.
        gLastContentLoadAttemptId = 0;
        if (result.error == rss_reader::FeedRefreshError::None && indexSaved) {
            setStatus("[OK]", "FEED CACHE UPDATED", false);
        }
    } else {
        // Keep the real HTTP/TLS/parser/SD error visible after a single-feed
        // refresh. A generic batch count previously erased it immediately.
        rss_reader::formatFeedRefreshFailure(result, gLastRefreshFailure,
                                              sizeof(gLastRefreshFailure));
        setStatus("[ERR]", gLastRefreshFailure, true);
    }

    if (failed) {
        ++gRefreshFailures;
    }
    ++gRefreshIndex;
    if (gRefreshIndex >= gRefreshTotal) {
        gRefreshActive = false;
        char message[64] = {0};
        rss_reader::formatFeedRefreshSummary(gLastRefreshFailure, gRefreshFailures,
                                            gRefreshTotal, message, sizeof(message));
        setStatus(gRefreshFailures ? "[!]" : "[OK]", message, gRefreshFailures != 0);
    } else {
        startNextRefresh();
    }
    markBothDirty();
}

void drawInternalNow() {
    rss_reader::RenderContext context{};
    context.model = &gModel;
    context.externalReady = gDisplay.isExternalReady();
    context.externalFocused = gDisplay.activeTarget() == DisplayTarget::External;
    context.sdMounted = gStorage.isMounted();
    context.usbOwned = gStorage.isUsbOwned();
    context.wifiConnected = gNetwork.connected();
    context.refreshing = gRefreshActive;

    auto& display = gDisplay.internal();
    display.startWrite();
    rss_reader::renderInternal(display, context);
    {
        char castBuf[22] = "CAST:OFF";
        uint16_t castCol = 0xC3C3;
        if (gRemoteCast.running()) {
            std::snprintf(castBuf, sizeof(castBuf), "http://%s",
                          gNetwork.ipAddress().c_str());
            castCol = (gRemoteCast.clientCount() > 0) ? 0xFE6C : 0xFD80;
        } else if (gNetwork.state() == NetworkState::Connecting) {
            std::strcpy(castBuf, "WIFI...");
        } else if (gCastStartFailed) {
            std::strcpy(castBuf, "CAST:ERR");
            castCol = 0xFE6C;
        } else if (!gNetwork.hasSavedCredentials()) {
            std::strcpy(castBuf, "NO WIFI");
        }
        display.setFont(&fonts::Font0);
        display.setTextWrap(false);
        display.setTextSize(1);
        display.setTextColor(castCol, 0x0820);
        display.fillRect(114, 3, 122, 9, 0x0820);
        display.setCursor(114, 3);
        display.printf("%-20.20s", castBuf);
    }
    display.endWrite();
    gInternalDirty = false;
    gInternalArticleDirty = false;
}

void drawExternalNow() {
    rss_reader::RenderContext context{};
    context.model = &gModel;
    context.externalReady = true;
    context.externalFocused = gDisplay.activeTarget() == DisplayTarget::External;
    context.sdMounted = gStorage.isMounted();
    context.usbOwned = gStorage.isUsbOwned();
    context.wifiConnected = gNetwork.connected();
    context.refreshing = gRefreshActive;
    gDisplay.renderExternal(rss_reader::renderExternalCallback, &context);
    gExternalDirty = false;
    gExternalArticleDirty = false;
}

void drawInternalArticleViewportNow() {
    rss_reader::RenderContext context{};
    context.model = &gModel;
    context.externalReady = gDisplay.isExternalReady();
    context.externalFocused = gDisplay.activeTarget() == DisplayTarget::External;
    context.sdMounted = gStorage.isMounted();
    context.usbOwned = gStorage.isUsbOwned();
    context.wifiConnected = gNetwork.connected();
    context.refreshing = gRefreshActive;

    auto& display = gDisplay.internal();
    display.startWrite();
    rss_reader::renderInternalArticleViewport(display, context);
    display.endWrite();
    gInternalArticleDirty = false;
}

void drawExternalArticleViewportNow() {
    rss_reader::RenderContext context{};
    context.model = &gModel;
    context.externalReady = true;
    context.externalFocused = gDisplay.activeTarget() == DisplayTarget::External;
    context.sdMounted = gStorage.isMounted();
    context.usbOwned = gStorage.isUsbOwned();
    context.wifiConnected = gNetwork.connected();
    context.refreshing = gRefreshActive;
    gDisplay.renderExternal(rss_reader::renderExternalArticleViewportCallback, &context);
    gExternalArticleDirty = false;
}

}  // namespace

void setup() {
    AppLifecycle::commitCooperativeRecovery();

    Serial.begin(115200);
    delay(100);
    bootLog("serial-ready");

    auto config = M5.config();
    M5Cardputer.begin(config, true);
    bootLog("m5-ready");

    gKeyboard.begin();
    bootLog("keyboard-ready");

    // Preserve the persisted display profile, then enforce the physically
    // validated ADV XL external-panel wiring and independent dual-surface mode.
    gConfig.loadFromNvs(gProfile);
    bootLog("config-nvs-ready");
    gProfile.external.enabled = true;
    gProfile.external.frequency = 40000000;
    gProfile.external.pins.miso = -1;
    gProfile.external.pins.dc = 6;
    gProfile.external.pins.rst = 3;
    gProfile.mode = DisplayMode::Independent;
    gProfile.internalRole = InternalDisplayRole::Status;

    // Configure the shared SPI3 bus mutex, then mount SD without making boot
    // availability conditional on the card. Configuration and cache access
    // are bounded and guarded by the same mutex as external rendering.
    gStorage.beginBus();
    bootLog("spi-mutex-ready");
    gDisplay.begin(gProfile, gStorage.spiMutex());
    gDisplay.enableMirror(true);
    bootLog("display-ready");
    gStorage.begin();
    bootLog("storage-ready");

    if (gDisplay.isExternalReady()) {
        gDisplay.setActiveTarget(DisplayTarget::External);
    } else {
        gDisplay.setActiveTarget(DisplayTarget::Internal);
    }

    loadConfiguration();
    bootLog("catalog-ready");
    loadArticleIndex();
    bootLog("article-index-ready");
    gClock.begin();
    bootLog("clock-ready");
    gNetwork.begin(true);
    gRemoteCast.begin(gDisplay, gKeyboard);
    if (gNetwork.connected()) {
        gCastStartFailed = !gRemoteCast.start();
    }
    bootLog("network-ready");
    gLastNetworkRevision = gNetwork.revision();
    if (!rss_reader::feedRefreshInit(gCacheStore)) {
        setStatus("[ERR]", "NETWORK WORKER INIT FAILED", true);
    }
    bootLog("refresh-worker-ready");
    markBothDirty();
    bootLog("setup-complete");

    Serial.printf("[rss-reader] Part 4 ext=%s sd=%s feeds=%u categories=%u wifi=%d heap=%u\n",
                  gDisplay.isExternalReady() ? "ready" : gDisplay.lastError(),
                  gStorage.isMounted() ? "ready" : "none",
                  static_cast<unsigned>(gModel.feedCount()),
                  static_cast<unsigned>(gModel.categoryCount()),
                  gNetwork.connected() ? 1 : 0,
                  static_cast<unsigned>(ESP.getFreeHeap()));
}

void loop() {
    M5Cardputer.update();
    gNetwork.update();
    const uint32_t nowMs = millis();
    if (gNetwork.connected() && !gRemoteCast.running()) {
        if (nowMs - gLastCastAttemptMs >= 3000 || gLastCastAttemptMs == 0) {
            gLastCastAttemptMs = nowMs;
            gCastStartFailed = !gRemoteCast.start();
            gInternalDirty = true;
        }
    } else if (!gNetwork.connected() && gRemoteCast.running()) {
        gRemoteCast.stop();
        gCastStartFailed = false;
        gInternalDirty = true;
    }
    if (gNetwork.state() != gLastNetState) {
        gLastNetState = gNetwork.state();
        gInternalDirty = true;
    }
    if (gRemoteCast.clientCount() != gLastCastClientCount) {
        gLastCastClientCount = gRemoteCast.clientCount();
        gInternalDirty = true;
    }
    gClock.update(gNetwork.connected());

    if (gNetwork.revision() != gLastNetworkRevision) {
        gLastNetworkRevision = gNetwork.revision();
        markBothDirty();
    }

    if (rss_reader::feedRefreshPoll(gRefreshResult)) {
        handleRefreshResult(gRefreshResult);
    }

    updateArticleViewport();
    KeyEvent key{};
    if (gKeyboard.poll(key)) {
        const rss_reader::Screen screenBefore = gModel.screen();
        const bool menuBefore = gModel.menuOpen();
        const rss_reader::ArticleSummary* articleBefore = gModel.currentArticle();
        const uint64_t articleIdBefore = articleBefore ? articleBefore->id : 0;
        const uint8_t scaleBefore = gModel.articleTextScale();
        const size_t anchorBefore = gModel.articleScrollAnchor();

        const rss_reader::InputEvent input = convertKeyEvent(key);
        const rss_reader::ModelCommand command = gModel.handleKey(input);

        if (command == rss_reader::ModelCommand::ToggleDisplayFocus) {
            gDisplay.toggleActiveTarget();
        } else if (command == rss_reader::ModelCommand::ExitToLauncher) {
            gRemoteCast.stop();
            gKeyboard.end();
            gStorage.end();
            delay(30);
            AppLifecycle::returnToLauncher();
        } else if (command == rss_reader::ModelCommand::SaveConfiguration) {
            const rss_reader::StoreError result = gRssStore.save(gModel.catalog());
            if (result == rss_reader::StoreError::Ok) {
                gModel.persistenceSucceeded();
            } else {
                char message[80] = {0};
                std::snprintf(message, sizeof(message), "[ERR] %s",
                              rss_reader::storeErrorMessage(result));
                gModel.persistenceFailed(message);
            }
        } else if (command == rss_reader::ModelCommand::RefreshAll) {
            beginRefresh(true);
        } else if (command == rss_reader::ModelCommand::RefreshSelectedFeed) {
            beginRefresh(false);
        } else if (command == rss_reader::ModelCommand::OpmlListDirectory) {
            listOpmlDirectory();
        } else if (command == rss_reader::ModelCommand::OpmlOpenFile) {
            openSelectedOpmlFile();
        }

        const rss_reader::ArticleSummary* articleAfter = gModel.currentArticle();
        const bool viewportOnlyChanged =
            command == rss_reader::ModelCommand::None &&
            screenBefore == rss_reader::Screen::ArticleReader &&
            gModel.screen() == rss_reader::Screen::ArticleReader &&
            !menuBefore && !gModel.menuOpen() && articleBefore && articleAfter &&
            articleIdBefore == articleAfter->id &&
            (scaleBefore != gModel.articleTextScale() ||
             anchorBefore != gModel.articleScrollAnchor());
        if (viewportOnlyChanged) {
            gInternalArticleDirty = true;
            gExternalArticleDirty = true;
        } else {
            markBothDirty();
        }
    }

    ensureArticleContentLoaded();
    updateArticleViewport();
    if (gModel.screen() != rss_reader::Screen::ArticleReader) {
        gLastContentLoadAttemptId = 0;
    }

    if (gInternalDirty) {
        drawInternalNow();
    } else if (gInternalArticleDirty) {
        drawInternalArticleViewportNow();
    }
    if (gExternalDirty) {
        drawExternalNow();
    } else if (gExternalArticleDirty) {
        drawExternalArticleViewportNow();
    }
    gRemoteCast.update();
    delay(5);
}
