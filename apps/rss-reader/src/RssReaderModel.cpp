#include "RssReaderModel.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace cardputer_os {
namespace rss_reader {

constexpr size_t RssReaderModel::kMaxArticles;
constexpr size_t RssReaderModel::kMenuCount;
constexpr size_t RssReaderModel::kMaxOpmlBrowserEntries;

namespace {

void copyText(char* destination, size_t capacity, const char* source) {
    if (!destination || capacity == 0) return;
    if (!source) {
        destination[0] = '\0';
        return;
    }
    std::strncpy(destination, source, capacity - 1);
    destination[capacity - 1] = '\0';
}

bool articleMatchesFeed(const ArticleSummary& article,
                        const RssCatalog& catalog,
                        size_t feedIndex) {
    return feedIndex < catalog.feedCount() &&
           article.feedId == catalog.feed(feedIndex).id;
}

bool isPrintableAscii(char value) {
    return value >= 32 && value <= 126;
}

char lowerAscii(char value) {
    const unsigned char byte = static_cast<unsigned char>(value);
    return byte >= 'A' && byte <= 'Z'
               ? static_cast<char>(byte - 'A' + 'a')
               : value;
}

bool equalsIgnoreCase(const char* a, const char* b) {
    if (!a || !b) return a == b;
    while (*a && *b) {
        if (lowerAscii(*a) != lowerAscii(*b)) return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

void parentDirectory(const char* path, char* output, size_t capacity) {
    if (!output || capacity == 0) return;
    output[0] = '\0';
    if (!path || path[0] == '\0' || std::strcmp(path, "/") == 0) {
        copyText(output, capacity, "/");
        return;
    }
    const char* slash = std::strrchr(path, '/');
    if (!slash || slash == path) {
        copyText(output, capacity, "/");
        return;
    }
    const size_t length = static_cast<size_t>(slash - path);
    const size_t copied = std::min(length, capacity - 1);
    std::memcpy(output, path, copied);
    output[copied] = '\0';
}

void childPath(const char* directory,
               const char* name,
               char* output,
               size_t capacity) {
    if (!output || capacity == 0) return;
    output[0] = '\0';
    if (!directory || !name) return;
    const int written = std::strcmp(directory, "/") == 0
                            ? std::snprintf(output, capacity, "/%s", name)
                            : std::snprintf(output, capacity, "%s/%s", directory, name);
    if (written < 0 || static_cast<size_t>(written) >= capacity) {
        output[0] = '\0';
    }
}

}  // namespace

void RssReaderModel::clearCatalog() {
    catalog_.clear();
    articleCount_ = 0;
    categorySelection_ = 0;
    feedSelection_ = 0;
    articleCursor_ = 0;
    feedCursor_ = 0;
    manageSelection_ = 0;
    activeCategory_ = kNoFilter;
    activeFeed_ = kNoFilter;
    listReturnScreen_ = Screen::AllFeeds;
    articleTextScale_ = kArticleTextScaleMin;
    resetArticleReadingPosition();
    resetOpmlState();
    screen_ = Screen::AllFeeds;
    menuOpen_ = false;
    pendingSave_ = false;
    pendingKind_ = PendingKind::None;
}

void RssReaderModel::restoreCatalog(const RssCatalog& catalog) {
    catalog_ = catalog;
    activeCategory_ = kNoFilter;
    activeFeed_ = kNoFilter;
    listReturnScreen_ = Screen::AllFeeds;
    articleCursor_ = 0;
    feedCursor_ = 0;
    resetArticleReadingPosition();
    resetOpmlState();
    clampSelections();
}

int16_t RssReaderModel::addArticle(const char* title, int16_t feedIndex, const char* date) {
    if (!title || title[0] == '\0' || articleCount_ >= kMaxArticles ||
        feedIndex < 0 || static_cast<size_t>(feedIndex) >= catalog_.feedCount()) {
        return -1;
    }
    const Feed& feed = catalog_.feed(feedIndex);
    ArticleSummary article;
    copyText(article.title, sizeof(article.title), title);
    copyText(article.published, sizeof(article.published), date ? date : "");
    article.feedId = feed.id;
    article.id = stableArticleId(feed.id, "", "", title, date ? date : "");
    articles_[articleCount_] = article;
    return static_cast<int16_t>(articleCount_++);
}

void RssReaderModel::replaceArticleSummaries(const ArticleSummary* summaries, size_t count) {
    articleCount_ = 0;
    contentArticleId_ = 0;
    if (!summaries) return;
    const size_t limit = std::min(count, kMaxArticles);
    for (size_t i = 0; i < limit; ++i) {
        if (summaries[i].id != 0 && summaries[i].feedId != 0) {
            articles_[articleCount_++] = summaries[i];
        }
    }
    if (articleCursor_ >= articleCount_) articleCursor_ = articleCount_ ? articleCount_ - 1 : 0;
}

void RssReaderModel::setArticleSummaryCount(size_t count) {
    articleCount_ = std::min(count, kMaxArticles);
    if (articleCursor_ >= articleCount_) articleCursor_ = articleCount_ ? articleCount_ - 1 : 0;
}

void RssReaderModel::upsertArticleSummaries(const ArticleSummary* summaries, size_t count) {
    if (!summaries) return;
    const ArticleSummary* selectedBefore = currentArticle();
    const uint64_t selectedId = selectedBefore ? selectedBefore->id : 0;
    const ArticleSummary selectedCopy = selectedBefore ? *selectedBefore : ArticleSummary{};
    for (size_t incomingIndex = count; incomingIndex > 0; --incomingIndex) {
        const ArticleSummary& incoming = summaries[incomingIndex - 1];
        if (incoming.id == 0 || incoming.feedId == 0) continue;
        size_t existing = articleCount_;
        for (size_t i = 0; i < articleCount_; ++i) {
            if (articles_[i].id == incoming.id) {
                existing = i;
                break;
            }
        }
        if (existing < articleCount_) {
            for (size_t i = existing + 1; i < articleCount_; ++i) {
                articles_[i - 1] = articles_[i];
            }
            --articleCount_;
        }
        if (articleCount_ >= kMaxArticles) --articleCount_;
        for (size_t i = articleCount_; i > 0; --i) {
            articles_[i] = articles_[i - 1];
        }
        articles_[0] = incoming;
        ++articleCount_;
    }

    // A background refresh can add several items ahead of the article being
    // read. Keep the selected stable ID visible rather than silently switching
    // the reader to whatever now occupies the same cursor slot.
    bool selectedFound = false;
    if (selectedId != 0) {
        const size_t visible = visibleArticleCount();
        for (size_t i = 0; i < visible; ++i) {
            const ArticleSummary* candidate = visibleArticle(i);
            if (candidate && candidate->id == selectedId) {
                articleCursor_ = i;
                selectedFound = true;
                break;
            }
        }
        if (!selectedFound) {
            if (articleCount_ >= kMaxArticles) {
                articles_[kMaxArticles - 1] = selectedCopy;
            } else {
                articles_[articleCount_++] = selectedCopy;
            }
            const size_t visible = visibleArticleCount();
            for (size_t i = 0; i < visible; ++i) {
                const ArticleSummary* candidate = visibleArticle(i);
                if (candidate && candidate->id == selectedId) {
                    articleCursor_ = i;
                    selectedFound = true;
                    break;
                }
            }
        }
    }
    if (!selectedFound && articleCursor_ >= articleCount_) {
        articleCursor_ = articleCount_ ? articleCount_ - 1 : 0;
    }
    if (!selectedFound) resetArticleReadingPosition();
}

const char* RssReaderModel::categoryRowLabel(size_t row) const {
    if (row == 0) return "ALL FEEDS";
    if (row == 1) return "UNCATEGORISED";
    const size_t categoryIndex = row - 2;
    return categoryIndex < catalog_.categoryCount() ? catalog_.category(categoryIndex).name : "";
}

size_t RssReaderModel::categoryRowFeedCount(size_t row) const {
    if (row == 0) return catalog_.feedCount();
    if (row == 1) return catalog_.feedCountForCategory(RssCatalog::kUncategorised);
    return categoryFeedCount(static_cast<int16_t>(row - 2));
}

size_t RssReaderModel::categoryRowArticleCount(size_t row) const {
    if (row == 0) return articleCount_;
    if (row == 1) return categoryArticleCount(RssCatalog::kUncategorised);
    return categoryArticleCount(static_cast<int16_t>(row - 2));
}

size_t RssReaderModel::categoryFeedCount(int16_t categoryIndex) const {
    return catalog_.feedCountForCategory(categoryIndex);
}

size_t RssReaderModel::categoryArticleCount(int16_t categoryIndex) const {
    size_t count = 0;
    for (size_t i = 0; i < articleCount_; ++i) {
        const int16_t feedIndex = catalog_.findFeedIndex(articles_[i].feedId);
        if (feedIndex >= 0 && catalog_.feed(feedIndex).categoryIndex == categoryIndex) {
            ++count;
        }
    }
    return count;
}

size_t RssReaderModel::feedArticleCount(size_t feedIndex) const {
    if (feedIndex >= catalog_.feedCount()) return 0;
    size_t count = 0;
    for (size_t i = 0; i < articleCount_; ++i) {
        if (articleMatchesFeed(articles_[i], catalog_, feedIndex)) ++count;
    }
    return count;
}

const Feed* RssReaderModel::selectedManageFeed() const {
    return manageSelection_ < catalog_.feedCount() ? &catalog_.feed(manageSelection_) : nullptr;
}

const Feed* RssReaderModel::selectedFeedForRefresh() const {
    if (screen_ == Screen::ManageFeeds) return selectedManageFeed();
    if (screen_ == Screen::FeedSelection) {
        return feedSelection_ < catalog_.feedCount() ? &catalog_.feed(feedSelection_) : nullptr;
    }
    if (screen_ == Screen::AllFeeds) return visibleFeed(feedCursor_);
    return nullptr;
}

const char* RssReaderModel::filterLabel() const {
    if (activeFeed_ >= 0 && static_cast<size_t>(activeFeed_) < catalog_.feedCount()) {
        return catalog_.feed(activeFeed_).name;
    }
    if (activeCategory_ == kUncategorisedFilter) return "UNCATEGORISED";
    if (activeCategory_ >= 0 &&
        static_cast<size_t>(activeCategory_) < catalog_.categoryCount()) {
        return catalog_.category(activeCategory_).name;
    }
    return "ALL FEEDS";
}

const char* RssReaderModel::filterKindLabel() const {
    if (activeFeed_ >= 0) return "FEED";
    if (activeCategory_ == kUncategorisedFilter) return "GROUP";
    if (activeCategory_ >= 0) return "CATEGORY";
    return "ALL";
}

size_t RssReaderModel::visibleArticleCount() const {
    size_t count = 0;
    if (activeFeed_ >= 0) {
        return static_cast<size_t>(activeFeed_) < catalog_.feedCount()
                   ? feedArticleCount(static_cast<size_t>(activeFeed_))
                   : 0;
    }
    for (size_t i = 0; i < articleCount_; ++i) {
        const int16_t feedIndex = catalog_.findFeedIndex(articles_[i].feedId);
        if (feedIndex < 0) continue;
        const int16_t category = catalog_.feed(feedIndex).categoryIndex;
        if (activeCategory_ == kNoFilter ||
            (activeCategory_ == kUncategorisedFilter &&
             category == RssCatalog::kUncategorised) ||
            category == activeCategory_) {
            ++count;
        }
    }
    return count;
}

const ArticleSummary* RssReaderModel::visibleArticle(size_t cursor) const {
    size_t visibleIndex = 0;
    for (size_t i = 0; i < articleCount_; ++i) {
        const ArticleSummary& candidate = articles_[i];
        const int16_t feedIndex = catalog_.findFeedIndex(candidate.feedId);
        if (feedIndex < 0) continue;
        const int16_t category = catalog_.feed(feedIndex).categoryIndex;
        bool matches = false;
        if (activeFeed_ >= 0) {
            matches = feedIndex == activeFeed_;
        } else if (activeCategory_ == kNoFilter) {
            matches = true;
        } else if (activeCategory_ == kUncategorisedFilter) {
            matches = category == RssCatalog::kUncategorised;
        } else {
            matches = category == activeCategory_;
        }
        if (!matches) continue;
        if (visibleIndex == cursor) return &candidate;
        ++visibleIndex;
    }
    return nullptr;
}

const ArticleSummary* RssReaderModel::currentArticle() const {
    return visibleArticle(articleCursor_);
}

const Feed* RssReaderModel::feedForArticle(const ArticleSummary& article) const {
    return catalog_.findFeed(article.feedId);
}

bool RssReaderModel::setCurrentArticleContent(const CachedArticle& content) {
    const ArticleSummary* summary = currentArticle();
    if (!summary || summary->id != content.summary.id ||
        summary->feedId != content.summary.feedId) {
        return false;
    }
    articleContent_ = content;
    contentArticleId_ = summary->id;
    return true;
}

const CachedArticle* RssReaderModel::currentArticleContent() const {
    const ArticleSummary* summary = currentArticle();
    return summary && contentArticleId_ == summary->id ? &articleContent_ : nullptr;
}

void RssReaderModel::setArticleViewport(size_t columns, size_t rows) {
    articleViewportColumns_ = std::max<size_t>(1, columns);
    articleViewportRows_ = std::max<size_t>(1, rows);

    const CachedArticle* content = currentArticleContent();
    if (!content || content->text[0] == '\0') return;
    const size_t maxStart = articleMaxStartLine(
        content->text, articleViewportColumns_, articleViewportRows_);
    const size_t current = articleLineIndexForOffset(
        content->text, articleViewportColumns_, articleScrollAnchor_);
    if (current > maxStart) {
        ArticleTextLine line;
        if (articleLineAt(content->text, articleViewportColumns_, maxStart, line)) {
            articleScrollAnchor_ = line.start;
        }
    }
}

void RssReaderModel::resetArticleReadingPosition() {
    articleScrollAnchor_ = 0;
    readingArticleId_ = 0;
}

void RssReaderModel::openCurrentArticle() {
    const ArticleSummary* article = currentArticle();
    if (!article) return;
    if (readingArticleId_ != article->id) {
        articleScrollAnchor_ = 0;
        readingArticleId_ = article->id;
    }
    screen_ = Screen::ArticleReader;
}

void RssReaderModel::scrollArticle(int direction) {
    const CachedArticle* content = currentArticleContent();
    if (!content || content->text[0] == '\0' || direction == 0) return;

    const size_t maxStart = articleMaxStartLine(
        content->text, articleViewportColumns_, articleViewportRows_);
    const size_t current = articleLineIndexForOffset(
        content->text, articleViewportColumns_, articleScrollAnchor_);
    size_t target = current;
    if (direction < 0) target = current > 0 ? current - 1 : 0;
    else target = std::min(current + 1, maxStart);
    if (target == current) return;

    ArticleTextLine line;
    if (articleLineAt(content->text, articleViewportColumns_, target, line)) {
        articleScrollAnchor_ = line.start;
    }
}

bool RssReaderModel::markArticleRead(uint64_t articleId, bool read) {
    bool found = false;
    for (size_t i = 0; i < articleCount_; ++i) {
        if (articles_[i].id == articleId) {
            articles_[i].read = read;
            found = true;
            break;
        }
    }
    if (contentArticleId_ == articleId) articleContent_.summary.read = read;
    return found;
}

bool RssReaderModel::applyRetrievedTitle(uint32_t feedId, const char* title) {
    return catalog_.setRetrievedTitle(feedId, title);
}

bool RssReaderModel::restoreFeedName(uint32_t feedId, const char* name, bool autoName) {
    return catalog_.restoreFeedName(feedId, name, autoName);
}

size_t RssReaderModel::visibleFeedCount() const {
    size_t count = 0;
    for (size_t i = 0; i < catalog_.feedCount(); ++i) {
        const Feed& candidate = catalog_.feed(i);
        if (activeFeed_ >= 0) {
            if (i == static_cast<size_t>(activeFeed_)) ++count;
        } else if (activeCategory_ == kNoFilter ||
                   (activeCategory_ == kUncategorisedFilter &&
                    candidate.categoryIndex == RssCatalog::kUncategorised) ||
                   candidate.categoryIndex == activeCategory_) {
            ++count;
        }
    }
    return count;
}

const Feed* RssReaderModel::visibleFeed(size_t cursor) const {
    size_t visibleIndex = 0;
    for (size_t i = 0; i < catalog_.feedCount(); ++i) {
        const Feed& candidate = catalog_.feed(i);
        bool matches = false;
        if (activeFeed_ >= 0) {
            matches = i == static_cast<size_t>(activeFeed_);
        } else if (activeCategory_ == kNoFilter ||
                   (activeCategory_ == kUncategorisedFilter &&
                    candidate.categoryIndex == RssCatalog::kUncategorised) ||
                   candidate.categoryIndex == activeCategory_) {
            matches = true;
        }
        if (!matches) continue;
        if (visibleIndex == cursor) return &candidate;
        ++visibleIndex;
    }
    return nullptr;
}

const char* RssReaderModel::formCategoryOptionLabel(size_t option) const {
    if (option == 0) return "UNCATEGORISED";
    const size_t categoryIndex = option - 1;
    return categoryIndex < catalog_.categoryCount() ? catalog_.category(categoryIndex).name : "";
}

const char* RssReaderModel::formError() const {
    return feedForm_.error;
}

const char* RssReaderModel::menuItemLabel(size_t index) {
    static const char* const labels[kMenuCount] = {
        "ALL FEEDS",
        "CATEGORIES",
        "SELECT FEED",
        "ADD FEED",
        "MANAGE FEEDS",
        "REFRESH",
        "IMPORT OPML",
        "SETTINGS",
        "EXIT TO ADV CONSOLE",
    };
    return index < kMenuCount ? labels[index] : "";
}

bool RssReaderModel::isMenuChord(const InputEvent& event) const {
    // M5Cardputer reports Fn as a held modifier while the matrix key remains a
    // printable character. Fn+M therefore arrives as Char('m'/'M') + fn=true,
    // not as a desktop-style Ctrl+M shortcut.
    return event.fn && event.action == InputAction::Char &&
           (event.ch == 'm' || event.ch == 'M');
}

bool RssReaderModel::isTextEntryActive() const {
    if (screen_ == Screen::CategoryForm) return true;
    return screen_ == Screen::FeedForm && feedForm_.field != FormField::Category;
}

void RssReaderModel::moveSelection(size_t& selection, size_t count, int direction) {
    if (count == 0) {
        selection = 0;
        return;
    }
    if (direction < 0) {
        selection = selection == 0 ? count - 1 : selection - 1;
    } else {
        selection = (selection + 1) % count;
    }
}

void RssReaderModel::moveArticleCursor(int direction, bool wrap) {
    const ArticleSummary* previous = currentArticle();
    const uint64_t previousId = previous ? previous->id : 0;
    const size_t count = visibleArticleCount();
    if (count == 0) {
        articleCursor_ = 0;
        contentArticleId_ = 0;
        resetArticleReadingPosition();
        return;
    }
    if (wrap) {
        if (direction < 0) {
            articleCursor_ = articleCursor_ == 0 ? count - 1 : articleCursor_ - 1;
        } else {
            articleCursor_ = (articleCursor_ + 1) % count;
        }
    } else {
        const size_t current = std::min(articleCursor_, count - 1);
        if (direction < 0) {
            articleCursor_ = current == 0 ? 0 : current - 1;
        } else {
            articleCursor_ = std::min(current + 1, count - 1);
        }
    }
    const ArticleSummary* selected = currentArticle();
    if (!selected || selected->id != previousId) {
        contentArticleId_ = 0;
        resetArticleReadingPosition();
    }
}

void RssReaderModel::moveFeedCursor(int direction) {
    const size_t count = visibleFeedCount();
    if (count == 0) {
        feedCursor_ = 0;
        return;
    }
    const size_t current = std::min(feedCursor_, count - 1);
    if (direction < 0) {
        feedCursor_ = current == 0 ? 0 : current - 1;
    } else {
        feedCursor_ = std::min(current + 1, count - 1);
    }
}

void RssReaderModel::resetFiltersAndCursors() {
    activeCategory_ = kNoFilter;
    activeFeed_ = kNoFilter;
    articleCursor_ = 0;
    feedCursor_ = 0;
}

void RssReaderModel::clampSelections() {
    if (categorySelection_ >= categoryRowCount()) {
        categorySelection_ = categoryRowCount() ? categoryRowCount() - 1 : 0;
    }
    if (feedSelection_ >= catalog_.feedCount()) {
        feedSelection_ = catalog_.feedCount() ? catalog_.feedCount() - 1 : 0;
    }
    if (manageSelection_ >= catalog_.feedCount()) {
        manageSelection_ = catalog_.feedCount() ? catalog_.feedCount() - 1 : 0;
    }
    const size_t visibleArticles = visibleArticleCount();
    if (visibleArticles == 0) articleCursor_ = 0;
    else if (articleCursor_ >= visibleArticles) articleCursor_ = visibleArticles - 1;
    const size_t visibleFeeds = visibleFeedCount();
    if (visibleFeeds == 0) feedCursor_ = 0;
    else if (feedCursor_ >= visibleFeeds) feedCursor_ = visibleFeeds - 1;
    if (activeFeed_ >= 0 && static_cast<size_t>(activeFeed_) >= catalog_.feedCount()) {
        activeFeed_ = kNoFilter;
    }
    if (activeCategory_ >= 0 &&
        static_cast<size_t>(activeCategory_) >= catalog_.categoryCount()) {
        activeCategory_ = kNoFilter;
    }
}

void RssReaderModel::setStatus(const char* message, bool isError) {
    copyText(status_, sizeof(status_), message ? message : "");
    statusIsError_ = isError;
}

void RssReaderModel::setStatus(const char* prefix,
                                const char* message,
                                bool isError) {
    char formatted[80] = {0};
    std::snprintf(formatted, sizeof(formatted), "%s %s",
                  prefix ? prefix : "", message ? message : "");
    setStatus(formatted, isError);
}

void RssReaderModel::setStorageStatus(const char* message, bool isError) {
    setStatus(message, isError);
}

void RssReaderModel::loadText(TextBuffer& buffer, const char* text, size_t capacity) {
    buffer = TextBuffer{};
    if (!text || capacity == 0) return;
    copyText(buffer.text, std::min(capacity, sizeof(buffer.text)), text);
    buffer.length = std::strlen(buffer.text);
    buffer.cursor = buffer.length;
}

bool RssReaderModel::insertCharacter(TextBuffer& buffer, char character, size_t capacity) {
    if (!isPrintableAscii(character)) return false;
    if (buffer.length >= capacity || buffer.length + 1 >= sizeof(buffer.text)) return false;
    for (size_t i = buffer.length; i > buffer.cursor; --i) {
        buffer.text[i] = buffer.text[i - 1];
    }
    buffer.text[buffer.cursor++] = character;
    ++buffer.length;
    buffer.text[buffer.length] = '\0';
    return true;
}

bool RssReaderModel::backspaceCharacter(TextBuffer& buffer) {
    if (buffer.cursor == 0 || buffer.length == 0) return false;
    for (size_t i = buffer.cursor - 1; i < buffer.length; ++i) {
        buffer.text[i] = buffer.text[i + 1];
    }
    --buffer.cursor;
    --buffer.length;
    return true;
}

void RssReaderModel::beginFeedForm(FormMode mode, const Feed* feed) {
    feedForm_ = FeedFormState{};
    feedForm_.mode = mode;
    feedForm_.field = FormField::Url;
    if (feed && mode == FormMode::EditFeed) {
        feedForm_.feedId = feed->id;
        loadText(feedForm_.url, feed->url, kRssMaxUrl);
        loadText(feedForm_.name, feed->name, kRssMaxFeedName);
        feedForm_.categoryIndex = feed->categoryIndex;
    } else {
        feedForm_.categoryIndex = RssCatalog::kUncategorised;
    }
    screen_ = Screen::FeedForm;
    menuOpen_ = false;
}

void RssReaderModel::beginCategoryForm(FormMode mode, size_t categoryIndex) {
    categoryForm_ = CategoryFormState{};
    categoryForm_.mode = mode;
    if (mode == FormMode::RenameCategory && categoryIndex < catalog_.categoryCount()) {
        categoryForm_.categoryIndex = categoryIndex;
        loadText(categoryForm_.name, catalog_.category(categoryIndex).name,
                 kRssMaxCategoryName);
    }
    screen_ = Screen::CategoryForm;
    menuOpen_ = false;
}

void RssReaderModel::beginDeleteFeed() {
    if (manageSelection_ >= catalog_.feedCount()) {
        setStatus("NO FEED SELECTED", true);
        return;
    }
    confirmKind_ = ConfirmKind::Feed;
    confirmSelection_ = 0;
    confirmFeed_ = catalog_.feed(manageSelection_);
    confirmFeedIndex_ = static_cast<int16_t>(manageSelection_);
    screen_ = Screen::DeleteConfirm;
    feedForm_.error[0] = '\0';
}

void RssReaderModel::beginDeleteCategory() {
    if (categorySelection_ < 2 || categorySelection_ - 2 >= catalog_.categoryCount()) {
        setStatus("IMPLICIT GROUPS CANNOT BE DELETED", true);
        return;
    }
    const size_t categoryIndex = categorySelection_ - 2;
    confirmKind_ = ConfirmKind::Category;
    confirmSelection_ = 0;
    confirmCategoryIndex_ = static_cast<int16_t>(categoryIndex);
    copyText(confirmCategoryName_, sizeof(confirmCategoryName_),
             catalog_.category(categoryIndex).name);
    confirmCategoryFeedCount_ = catalog_.feedCountForCategory(
        static_cast<int16_t>(categoryIndex));
    screen_ = Screen::DeleteConfirm;
}

ModelCommand RssReaderModel::submitFeedForm() {
    rollbackCatalog_ = catalog_;
    ConfigError error = ConfigError::None;
    if (feedForm_.mode == FormMode::AddFeed) {
        uint32_t id = 0;
        if (!catalog_.addFeed(feedForm_.url.text, feedForm_.name.text,
                              feedForm_.categoryIndex, error, &id)) {
            copyText(feedForm_.error, sizeof(feedForm_.error), configErrorMessage(error));
            return ModelCommand::None;
        }
        pendingFeedId_ = id;
        pendingKind_ = PendingKind::AddFeed;
    } else {
        if (!catalog_.updateFeed(feedForm_.feedId, feedForm_.url.text,
                                 feedForm_.name.text, feedForm_.categoryIndex,
                                 error)) {
            copyText(feedForm_.error, sizeof(feedForm_.error), configErrorMessage(error));
            return ModelCommand::None;
        }
        pendingFeedId_ = feedForm_.feedId;
        pendingKind_ = PendingKind::EditFeed;
    }
    pendingSave_ = true;
    return ModelCommand::SaveConfiguration;
}

ModelCommand RssReaderModel::submitCategoryForm() {
    rollbackCatalog_ = catalog_;
    ConfigError error = ConfigError::None;
    if (categoryForm_.mode == FormMode::AddCategory) {
        if (!catalog_.createCategory(categoryForm_.name.text, error)) {
            copyText(categoryForm_.error, sizeof(categoryForm_.error),
                     configErrorMessage(error));
            return ModelCommand::None;
        }
        pendingCategoryIndex_ = catalog_.categoryCount() - 1;
        pendingKind_ = PendingKind::AddCategory;
    } else {
        if (!catalog_.renameCategory(categoryForm_.categoryIndex,
                                     categoryForm_.name.text, error)) {
            copyText(categoryForm_.error, sizeof(categoryForm_.error),
                     configErrorMessage(error));
            return ModelCommand::None;
        }
        pendingCategoryIndex_ = categoryForm_.categoryIndex;
        pendingKind_ = PendingKind::RenameCategory;
    }
    pendingSave_ = true;
    return ModelCommand::SaveConfiguration;
}

ModelCommand RssReaderModel::confirmCheckedAction() {
    if (confirmSelection_ == 0) {
        screen_ = confirmKind_ == ConfirmKind::Feed ? Screen::ManageFeeds : Screen::Categories;
        return ModelCommand::None;
    }

    rollbackCatalog_ = catalog_;
    if (confirmKind_ == ConfirmKind::Feed) {
        if (!catalog_.removeFeed(confirmFeed_.id)) {
            setStatus("FEED NOT FOUND", true);
            screen_ = Screen::ManageFeeds;
            return ModelCommand::None;
        }
        pendingKind_ = PendingKind::DeleteFeed;
    } else {
        ConfigError error = ConfigError::None;
        if (!catalog_.deleteCategory(static_cast<size_t>(confirmCategoryIndex_),
                                     pendingMovedFeeds_, error)) {
            setStatus(configErrorMessage(error), true);
            screen_ = Screen::Categories;
            return ModelCommand::None;
        }
        pendingKind_ = PendingKind::DeleteCategory;
    }
    pendingSave_ = true;
    return ModelCommand::SaveConfiguration;
}

ModelCommand RssReaderModel::handleFeedFormKey(InputAction action, char character) {
    if (action == InputAction::Esc) {
        screen_ = Screen::ManageFeeds;
        feedForm_.error[0] = '\0';
        return ModelCommand::None;
    }
    if (action == InputAction::Up || action == InputAction::Down) {
        const int field = static_cast<int>(feedForm_.field);
        const int next = (field + (action == InputAction::Up ? 2 : 1)) % 3;
        feedForm_.field = static_cast<FormField>(next);
        feedForm_.error[0] = '\0';
        return ModelCommand::None;
    }

    if (feedForm_.field == FormField::Category) {
        const size_t options = formCategoryOptionCount();
        size_t option = feedForm_.categoryIndex == RssCatalog::kUncategorised
                            ? 0
                            : static_cast<size_t>(feedForm_.categoryIndex + 1);
        if (action == InputAction::Left && options > 0) {
            option = option == 0 ? options - 1 : option - 1;
            feedForm_.categoryIndex = option == 0
                                          ? RssCatalog::kUncategorised
                                          : static_cast<int16_t>(option - 1);
            feedForm_.error[0] = '\0';
        } else if (action == InputAction::Right && options > 0) {
            option = (option + 1) % options;
            feedForm_.categoryIndex = option == 0
                                          ? RssCatalog::kUncategorised
                                          : static_cast<int16_t>(option - 1);
            feedForm_.error[0] = '\0';
        } else if (action == InputAction::Enter) {
            return submitFeedForm();
        }
        return ModelCommand::None;
    }

    TextBuffer& buffer = feedForm_.field == FormField::Url ? feedForm_.url : feedForm_.name;
    const size_t capacity = feedForm_.field == FormField::Url ? kRssMaxUrl : kRssMaxFeedName;
    if (action == InputAction::Left) {
        if (buffer.cursor > 0) --buffer.cursor;
    } else if (action == InputAction::Right) {
        if (buffer.cursor < buffer.length) ++buffer.cursor;
    } else if (action == InputAction::Back) {
        backspaceCharacter(buffer);
        feedForm_.error[0] = '\0';
    } else if (action == InputAction::Char) {
        if (!insertCharacter(buffer, character, capacity)) {
            copyText(feedForm_.error, sizeof(feedForm_.error), "FIELD LIMIT REACHED");
        } else {
            feedForm_.error[0] = '\0';
        }
    } else if (action == InputAction::Enter) {
        feedForm_.field = feedForm_.field == FormField::Url ? FormField::Name
                                                             : FormField::Category;
    }
    return ModelCommand::None;
}

ModelCommand RssReaderModel::handleCategoryFormKey(InputAction action, char character) {
    if (action == InputAction::Esc) {
        screen_ = Screen::Categories;
        categoryForm_.error[0] = '\0';
    } else if (action == InputAction::Back) {
        backspaceCharacter(categoryForm_.name);
        categoryForm_.error[0] = '\0';
    } else if (action == InputAction::Left) {
        if (categoryForm_.name.cursor > 0) --categoryForm_.name.cursor;
    } else if (action == InputAction::Right) {
        if (categoryForm_.name.cursor < categoryForm_.name.length) {
            ++categoryForm_.name.cursor;
        }
    } else if (action == InputAction::Char) {
        if (!insertCharacter(categoryForm_.name, character, kRssMaxCategoryName)) {
            copyText(categoryForm_.error, sizeof(categoryForm_.error), "FIELD LIMIT REACHED");
        } else {
            categoryForm_.error[0] = '\0';
        }
    } else if (action == InputAction::Enter) {
        return submitCategoryForm();
    }
    return ModelCommand::None;
}

ModelCommand RssReaderModel::handleDeleteConfirmKey(InputAction action) {
    if (action == InputAction::Esc || action == InputAction::Back) {
        screen_ = confirmKind_ == ConfirmKind::Feed ? Screen::ManageFeeds : Screen::Categories;
        return ModelCommand::None;
    }
    if (action == InputAction::Up || action == InputAction::Down ||
        action == InputAction::Left || action == InputAction::Right) {
        confirmSelection_ = confirmSelection_ == 0 ? 1 : 0;
        return ModelCommand::None;
    }
    if (action == InputAction::Enter) return confirmCheckedAction();
    return ModelCommand::None;
}

void RssReaderModel::resetOpmlState() {
    for (size_t i = 0; i < kMaxOpmlBrowserEntries; ++i) {
        opmlEntries_[i] = RssDirectoryEntry{};
    }
    opmlEntryCount_ = 0;
    opmlEntrySelection_ = 0;
    opmlBrowserTruncated_ = false;
    copyText(opmlDirectory_, sizeof(opmlDirectory_), "/");
    opmlSourcePath_[0] = '\0';
    opmlError_[0] = '\0';
    opmlReturnScreen_ = Screen::AllFeeds;
    std::memset(&opmlData_, 0, sizeof(opmlData_));
    for (size_t i = 0; i < kOpmlMaxGroups; ++i) {
        opmlMappings_[i] = kOpmlMapUncategorised;
        opmlResolvedGroups_[i] = kOpmlMapUncategorised;
    }
    opmlPreviewSelection_ = 0;
    opmlGroupSelection_ = 0;
    opmlConfirmSelection_ = 0;
    opmlImportedCount_ = 0;
    opmlDuplicateSkipped_ = 0;
    opmlInvalidCount_ = 0;
    opmlCapacitySkipped_ = 0;
    opmlCreatedCategories_ = 0;
    opmlResultToBrowser_ = false;
}

void RssReaderModel::setOpmlBrowserEntries(size_t count, bool truncated) {
    opmlEntryCount_ = std::min(count, kMaxOpmlBrowserEntries);
    opmlBrowserTruncated_ = truncated;
    if (opmlEntryCount_ == 0) opmlEntrySelection_ = 0;
    else if (opmlEntrySelection_ >= opmlEntryCount_) {
        opmlEntrySelection_ = opmlEntryCount_ - 1;
    }
    opmlError_[0] = '\0';
}

void RssReaderModel::opmlListingFailed(const char* message) {
    copyText(opmlError_, sizeof(opmlError_), message ? message : "SD READ FAILED");
    opmlEntryCount_ = 0;
    opmlEntrySelection_ = 0;
    setStatus("[ERR]", opmlError_, true);
}

void RssReaderModel::opmlParseCompleted(const char* path, OpmlParseError error) {
    copyText(opmlSourcePath_, sizeof(opmlSourcePath_), path ? path : "");
    opmlError_[0] = '\0';
    opmlPreviewSelection_ = 0;
    opmlGroupSelection_ = 0;
    opmlConfirmSelection_ = 0;
    opmlImportedCount_ = 0;
    opmlCreatedCategories_ = 0;
    if (error != OpmlParseError::None) {
        opmlFileFailed(opmlParseErrorMessage(error));
        return;
    }

    initialiseOpmlMappings();
    opmlDuplicateSkipped_ = opmlData_.duplicateCount;
    opmlInvalidCount_ = opmlData_.invalidCount;
    opmlCapacitySkipped_ = opmlData_.capacitySkippedCount;
    if (opmlData_.subscriptionCount == 0) {
        screen_ = Screen::OpmlResult;
        opmlResultToBrowser_ = true;
        setStatus("[--]", "OPML CONTAINS NO NEW FEEDS", false);
        return;
    }

    screen_ = Screen::OpmlPreview;
    char message[64] = {0};
    std::snprintf(message, sizeof(message), "%u FEEDS / %u GROUPS FOUND",
                  static_cast<unsigned>(opmlData_.subscriptionCount),
                  static_cast<unsigned>(opmlData_.groupCount));
    setStatus("[OK]", message, false);
}

void RssReaderModel::opmlFileFailed(const char* message) {
    std::memset(&opmlData_, 0, sizeof(opmlData_));
    opmlDuplicateSkipped_ = 0;
    opmlInvalidCount_ = 0;
    opmlCapacitySkipped_ = 0;
    opmlImportedCount_ = 0;
    opmlCreatedCategories_ = 0;
    copyText(opmlError_, sizeof(opmlError_),
             message && message[0] ? message : "OPML IMPORT FAILED");
    screen_ = Screen::OpmlResult;
    opmlResultToBrowser_ = true;
    setStatus("[ERR]", opmlError_, true);
}

const OpmlSubscription* RssReaderModel::selectedOpmlSubscription() const {
    return opmlPreviewSelection_ < opmlData_.subscriptionCount
               ? &opmlData_.subscriptions[opmlPreviewSelection_]
               : nullptr;
}

const char* RssReaderModel::opmlGroupName(size_t index) const {
    return index < opmlData_.groupCount ? opmlData_.groups[index] : "";
}

int16_t RssReaderModel::opmlGroupDestination(size_t index) const {
    return index < opmlData_.groupCount
               ? opmlMappings_[index]
               : kOpmlMapUncategorised;
}

const char* RssReaderModel::opmlGroupDestinationLabel(size_t index,
                                                       char* output,
                                                       size_t capacity) const {
    if (!output || capacity == 0) return "";
    output[0] = '\0';
    if (index >= opmlData_.groupCount) return output;
    const int16_t destination = opmlMappings_[index];
    if (destination == kOpmlMapNewCategory) {
        std::snprintf(output, capacity, "NEW: %s", opmlData_.groups[index]);
    } else if (destination >= 0 &&
               static_cast<size_t>(destination) < catalog_.categoryCount()) {
        copyText(output, capacity, catalog_.category(destination).name);
    } else {
        copyText(output, capacity, "UNCATEGORISED");
    }
    return output;
}

size_t RssReaderModel::opmlPlannedNewCategories() const {
    size_t count = 0;
    for (size_t i = 0; i < opmlData_.groupCount; ++i) {
        if (opmlMappings_[i] == kOpmlMapNewCategory) ++count;
    }
    return count;
}

size_t RssReaderModel::countOtherNewMappings(size_t groupIndex) const {
    size_t count = 0;
    for (size_t i = 0; i < opmlData_.groupCount; ++i) {
        if (i != groupIndex && opmlMappings_[i] == kOpmlMapNewCategory) ++count;
    }
    return count;
}

int16_t RssReaderModel::findExistingCategory(const char* name) const {
    if (!name) return -1;
    for (size_t i = 0; i < catalog_.categoryCount(); ++i) {
        if (equalsIgnoreCase(catalog_.category(i).name, name)) {
            return static_cast<int16_t>(i);
        }
    }
    return -1;
}

size_t RssReaderModel::findOpmlGroup(const char* name) const {
    if (!name || name[0] == '\0') return kOpmlMaxGroups;
    for (size_t i = 0; i < opmlData_.groupCount; ++i) {
        if (equalsIgnoreCase(opmlData_.groups[i], name)) return i;
    }
    return kOpmlMaxGroups;
}

void RssReaderModel::initialiseOpmlMappings() {
    size_t newMappings = 0;
    for (size_t i = 0; i < opmlData_.groupCount; ++i) {
        const int16_t existing = findExistingCategory(opmlData_.groups[i]);
        if (existing >= 0) {
            opmlMappings_[i] = existing;
        } else if (catalog_.categoryCount() + newMappings <
                   RssCatalog::kMaxCategories) {
            opmlMappings_[i] = kOpmlMapNewCategory;
            ++newMappings;
        } else {
            opmlMappings_[i] = kOpmlMapUncategorised;
        }
        opmlResolvedGroups_[i] = kOpmlMapUncategorised;
    }
}

void RssReaderModel::cycleOpmlDestination(size_t groupIndex, int direction) {
    if (groupIndex >= opmlData_.groupCount) return;

    int16_t options[RssCatalog::kMaxCategories + 2] = {0};
    size_t optionCount = 0;
    for (size_t i = 0; i < catalog_.categoryCount(); ++i) {
        options[optionCount++] = static_cast<int16_t>(i);
    }
    const bool nameCollision =
        findExistingCategory(opmlData_.groups[groupIndex]) >= 0;
    const bool canCreate =
        opmlMappings_[groupIndex] == kOpmlMapNewCategory ||
        (catalog_.categoryCount() + countOtherNewMappings(groupIndex) <
             RssCatalog::kMaxCategories &&
         !nameCollision);
    if (canCreate && !nameCollision) options[optionCount++] = kOpmlMapNewCategory;
    options[optionCount++] = kOpmlMapUncategorised;

    size_t current = 0;
    for (size_t i = 0; i < optionCount; ++i) {
        if (options[i] == opmlMappings_[groupIndex]) {
            current = i;
            break;
        }
    }
    if (direction < 0) {
        current = current == 0 ? optionCount - 1 : current - 1;
    } else {
        current = (current + 1) % optionCount;
    }
    opmlMappings_[groupIndex] = options[current];
}

ModelCommand RssReaderModel::beginOpmlImport() {
    const Screen returnScreen = screen_;
    resetOpmlState();
    opmlReturnScreen_ = returnScreen;
    screen_ = Screen::OpmlBrowser;
    menuOpen_ = false;
    setStatus("[--]", "SELECT AN OPML FILE", false);
    return ModelCommand::OpmlListDirectory;
}

void RssReaderModel::closeOpmlWorkflow() {
    if (opmlReturnScreen_ == Screen::OpmlBrowser ||
        opmlReturnScreen_ == Screen::OpmlPreview ||
        opmlReturnScreen_ == Screen::OpmlMapping ||
        opmlReturnScreen_ == Screen::OpmlConfirm ||
        opmlReturnScreen_ == Screen::OpmlResult) {
        opmlReturnScreen_ = Screen::AllFeeds;
    }
    screen_ = opmlReturnScreen_;
    menuOpen_ = false;
}

ModelCommand RssReaderModel::handleOpmlBrowserKey(InputAction action, char character) {
    if (action == InputAction::Up || action == InputAction::Down) {
        moveSelection(opmlEntrySelection_, opmlEntryCount_,
                      action == InputAction::Up ? -1 : 1);
        return ModelCommand::None;
    }
    if (action == InputAction::Char && (character == 'r' || character == 'R')) {
        return ModelCommand::OpmlListDirectory;
    }
    if (action == InputAction::Back || action == InputAction::Esc) {
        if (std::strcmp(opmlDirectory_, "/") != 0) {
            char parent[kRssMaxSdPath + 1] = {0};
            parentDirectory(opmlDirectory_, parent, sizeof(parent));
            copyText(opmlDirectory_, sizeof(opmlDirectory_), parent);
            opmlEntryCount_ = 0;
            opmlEntrySelection_ = 0;
            return ModelCommand::OpmlListDirectory;
        }
        closeOpmlWorkflow();
        return ModelCommand::None;
    }
    if (action != InputAction::Enter || opmlEntryCount_ == 0) {
        return ModelCommand::None;
    }

    const RssDirectoryEntry& entry = opmlEntries_[opmlEntrySelection_];
    char path[kRssMaxSdPath + 1] = {0};
    childPath(opmlDirectory_, entry.name, path, sizeof(path));
    if (path[0] == '\0') {
        setStatus("[ERR]", "SD PATH TOO LONG", true);
        return ModelCommand::None;
    }
    if (entry.isDirectory) {
        copyText(opmlDirectory_, sizeof(opmlDirectory_), path);
        opmlEntryCount_ = 0;
        opmlEntrySelection_ = 0;
        return ModelCommand::OpmlListDirectory;
    }
    copyText(opmlSourcePath_, sizeof(opmlSourcePath_), path);
    return ModelCommand::OpmlOpenFile;
}

ModelCommand RssReaderModel::handleOpmlPreviewKey(InputAction action) {
    if (action == InputAction::Back || action == InputAction::Esc) {
        screen_ = Screen::OpmlBrowser;
        return ModelCommand::None;
    }
    if (action == InputAction::Up || action == InputAction::Down) {
        moveSelection(opmlPreviewSelection_, opmlData_.subscriptionCount,
                      action == InputAction::Up ? -1 : 1);
        return ModelCommand::None;
    }
    if (action == InputAction::Enter && opmlData_.subscriptionCount > 0) {
        opmlGroupSelection_ = 0;
        opmlConfirmSelection_ = 0;
        screen_ = opmlData_.groupCount > 0 ? Screen::OpmlMapping
                                           : Screen::OpmlConfirm;
    }
    return ModelCommand::None;
}

ModelCommand RssReaderModel::handleOpmlMappingKey(InputAction action) {
    if (action == InputAction::Back || action == InputAction::Esc) {
        screen_ = Screen::OpmlPreview;
        return ModelCommand::None;
    }
    if (action == InputAction::Up || action == InputAction::Down) {
        moveSelection(opmlGroupSelection_, opmlData_.groupCount,
                      action == InputAction::Up ? -1 : 1);
    } else if (action == InputAction::Left) {
        cycleOpmlDestination(opmlGroupSelection_, -1);
    } else if (action == InputAction::Right) {
        cycleOpmlDestination(opmlGroupSelection_, 1);
    } else if (action == InputAction::Enter) {
        opmlConfirmSelection_ = 0;
        screen_ = Screen::OpmlConfirm;
    }
    return ModelCommand::None;
}

ModelCommand RssReaderModel::handleOpmlConfirmKey(InputAction action) {
    if (action == InputAction::Back || action == InputAction::Esc) {
        screen_ = opmlData_.groupCount > 0 ? Screen::OpmlMapping
                                           : Screen::OpmlPreview;
        return ModelCommand::None;
    }
    if (action == InputAction::Up || action == InputAction::Down ||
        action == InputAction::Left || action == InputAction::Right) {
        opmlConfirmSelection_ = opmlConfirmSelection_ == 0 ? 1 : 0;
        return ModelCommand::None;
    }
    if (action == InputAction::Enter) {
        if (opmlConfirmSelection_ == 0) {
            screen_ = opmlData_.groupCount > 0 ? Screen::OpmlMapping
                                               : Screen::OpmlPreview;
            return ModelCommand::None;
        }
        return prepareOpmlImport();
    }
    return ModelCommand::None;
}

ModelCommand RssReaderModel::handleOpmlResultKey(InputAction action) {
    if (action == InputAction::Enter || action == InputAction::Esc ||
        action == InputAction::Back) {
        if (opmlResultToBrowser_) {
            screen_ = Screen::OpmlBrowser;
            opmlResultToBrowser_ = false;
        } else {
            screen_ = Screen::AllFeeds;
            resetFiltersAndCursors();
            listReturnScreen_ = Screen::AllFeeds;
            clampSelections();
        }
        menuOpen_ = false;
    }
    return ModelCommand::None;
}

ModelCommand RssReaderModel::prepareOpmlImport() {
    rollbackCatalog_ = catalog_;
    opmlError_[0] = '\0';
    const size_t plannedNew = opmlPlannedNewCategories();
    const size_t freeCategories =
        catalog_.categoryCount() < RssCatalog::kMaxCategories
            ? RssCatalog::kMaxCategories - catalog_.categoryCount()
            : 0;
    if (plannedNew > freeCategories) {
        copyText(opmlError_, sizeof(opmlError_), "CATEGORY LIMIT EXCEEDED");
        screen_ = Screen::OpmlMapping;
        setStatus("[!]", opmlError_, true);
        return ModelCommand::None;
    }

    for (size_t i = 0; i < opmlData_.groupCount; ++i) {
        if (opmlMappings_[i] == kOpmlMapNewCategory &&
            findExistingCategory(opmlData_.groups[i]) >= 0) {
            copyText(opmlError_, sizeof(opmlError_), "CATEGORY NAME ALREADY EXISTS");
            screen_ = Screen::OpmlMapping;
            setStatus("[!]", opmlError_, true);
            return ModelCommand::None;
        }
        if (opmlMappings_[i] >= 0 &&
            static_cast<size_t>(opmlMappings_[i]) >= catalog_.categoryCount()) {
            copyText(opmlError_, sizeof(opmlError_), "IMPORT MAPPING INVALID");
            screen_ = Screen::OpmlMapping;
            setStatus("[!]", opmlError_, true);
            return ModelCommand::None;
        }
    }

    size_t createdCategories = 0;
    ConfigError error = ConfigError::None;
    for (size_t i = 0; i < opmlData_.groupCount; ++i) {
        if (opmlMappings_[i] != kOpmlMapNewCategory) {
            opmlResolvedGroups_[i] = opmlMappings_[i];
            continue;
        }
        if (!catalog_.createCategory(opmlData_.groups[i], error)) {
            catalog_ = rollbackCatalog_;
            opmlResolvedGroups_[i] = kOpmlMapUncategorised;
            copyText(opmlError_, sizeof(opmlError_), configErrorMessage(error));
            screen_ = Screen::OpmlMapping;
            setStatus("[!]", opmlError_, true);
            return ModelCommand::None;
        }
        opmlResolvedGroups_[i] = static_cast<int16_t>(catalog_.categoryCount() - 1);
        ++createdCategories;
    }

    size_t imported = 0;
    size_t duplicates = 0;
    size_t invalid = 0;
    size_t capacity = 0;
    for (size_t i = 0; i < opmlData_.subscriptionCount; ++i) {
        const OpmlSubscription& subscription = opmlData_.subscriptions[i];
        const size_t groupIndex = findOpmlGroup(subscription.groupName);
        const int16_t destination =
            groupIndex < opmlData_.groupCount
                ? opmlResolvedGroups_[groupIndex]
                : RssCatalog::kUncategorised;
        if (catalog_.addFeed(subscription.url,
                             subscription.autoTitle ? "" : subscription.title,
                             destination, error, nullptr)) {
            ++imported;
        } else if (error == ConfigError::DuplicateUrl) {
            ++duplicates;
        } else if (error == ConfigError::FeedLimit) {
            ++capacity;
        } else {
            ++invalid;
        }
    }

    opmlImportedCount_ = imported;
    opmlDuplicateSkipped_ = opmlData_.duplicateCount + duplicates;
    opmlInvalidCount_ = opmlData_.invalidCount + invalid;
    opmlCapacitySkipped_ = opmlData_.capacitySkippedCount + capacity;
    opmlCreatedCategories_ = createdCategories;

    if (imported == 0) {
        catalog_ = rollbackCatalog_;
        opmlCreatedCategories_ = 0;
        opmlResultToBrowser_ = false;
        screen_ = Screen::OpmlResult;
        setStatus("[--]", "NO NEW FEEDS IMPORTED", true);
        return ModelCommand::None;
    }

    pendingSave_ = true;
    pendingKind_ = PendingKind::ImportOpml;
    return ModelCommand::SaveConfiguration;
}

ModelCommand RssReaderModel::handleMenuKey(InputAction action) {
    menuNotice_[0] = '\0';
    if (action == InputAction::Up) {
        moveSelection(menuSelection_, kMenuCount, -1);
        return ModelCommand::None;
    }
    if (action == InputAction::Down) {
        moveSelection(menuSelection_, kMenuCount, 1);
        return ModelCommand::None;
    }
    if (action == InputAction::Esc || action == InputAction::Back) {
        menuOpen_ = false;
        return ModelCommand::None;
    }
    if (action != InputAction::Enter) return ModelCommand::None;

    switch (menuSelection_) {
        case 0:
            screen_ = Screen::AllFeeds;
            resetFiltersAndCursors();
            listReturnScreen_ = Screen::AllFeeds;
            resetArticleReadingPosition();
            clampSelections();
            menuOpen_ = false;
            break;
        case 1:
            screen_ = Screen::Categories;
            menuOpen_ = false;
            break;
        case 2:
            screen_ = Screen::FeedSelection;
            menuOpen_ = false;
            break;
        case 3:
            beginFeedForm(FormMode::AddFeed, nullptr);
            break;
        case 4:
            screen_ = Screen::ManageFeeds;
            clampSelections();
            menuOpen_ = false;
            break;
        case 5:
            menuOpen_ = false;
            return ModelCommand::RefreshAll;
        case 6:
            return beginOpmlImport();
        case 7:
            copyText(menuNotice_, sizeof(menuNotice_), "[LATER] SETTINGS PLACEHOLDER");
            break;
        case 8:
            menuOpen_ = false;
            return ModelCommand::ExitToLauncher;
        default:
            break;
    }
    return ModelCommand::None;
}

ModelCommand RssReaderModel::handleScreenKey(InputAction action, char character, bool ctrl) {
    if (screen_ == Screen::OpmlBrowser) return handleOpmlBrowserKey(action, character);
    if (screen_ == Screen::OpmlPreview) return handleOpmlPreviewKey(action);
    if (screen_ == Screen::OpmlMapping) return handleOpmlMappingKey(action);
    if (screen_ == Screen::OpmlConfirm) return handleOpmlConfirmKey(action);
    if (screen_ == Screen::OpmlResult) return handleOpmlResultKey(action);
    if (screen_ == Screen::FeedForm) return handleFeedFormKey(action, character);
    if (screen_ == Screen::CategoryForm) return handleCategoryFormKey(action, character);
    if (screen_ == Screen::DeleteConfirm) return handleDeleteConfirmKey(action);

    if (screen_ == Screen::Categories) {
        if (action == InputAction::Up || action == InputAction::Down) {
            moveSelection(categorySelection_, categoryRowCount(),
                          action == InputAction::Up ? -1 : 1);
            return ModelCommand::None;
        }
        if (action == InputAction::Enter) {
            const int16_t selectedFilter = categorySelection_ == 0
                                               ? kNoFilter
                                               : (categorySelection_ == 1
                                                      ? kUncategorisedFilter
                                                      : static_cast<int16_t>(categorySelection_ - 2));
            resetFiltersAndCursors();
            activeCategory_ = selectedFilter;
            listReturnScreen_ = Screen::Categories;
            screen_ = Screen::AllFeeds;
            return ModelCommand::None;
        }
        if (action == InputAction::Char) {
            if (character == 'n' || character == 'N') {
                if (catalog_.categoryCount() >= RssCatalog::kMaxCategories) {
                    setStatus(configErrorMessage(ConfigError::CategoryLimit), true);
                } else {
                    beginCategoryForm(FormMode::AddCategory, 0);
                }
            } else if (character == 'e' || character == 'E') {
                if (categorySelection_ < 2) {
                    setStatus("IMPLICIT GROUPS CANNOT BE RENAMED", true);
                } else {
                    beginCategoryForm(FormMode::RenameCategory, categorySelection_ - 2);
                }
            } else if (character == 'd' || character == 'D') {
                beginDeleteCategory();
            }
            return ModelCommand::None;
        }
        if (action == InputAction::Esc || action == InputAction::Back) {
            screen_ = Screen::AllFeeds;
        }
        return ModelCommand::None;
    }

    if (screen_ == Screen::FeedSelection) {
        if (action == InputAction::Up || action == InputAction::Down) {
            moveSelection(feedSelection_, catalog_.feedCount(),
                          action == InputAction::Up ? -1 : 1);
            return ModelCommand::None;
        }
        if (action == InputAction::Enter && feedSelection_ < catalog_.feedCount()) {
            activeCategory_ = kNoFilter;
            activeFeed_ = static_cast<int16_t>(feedSelection_);
            articleCursor_ = 0;
            feedCursor_ = 0;
            listReturnScreen_ = Screen::FeedSelection;
            resetArticleReadingPosition();
            screen_ = Screen::AllFeeds;
            if (feedArticleCount(feedSelection_) == 0) {
                setStatus("NO CACHED ARTICLES - PRESS R", false);
            }
            return ModelCommand::None;
        }
        if (action == InputAction::Char && (character == 'n' || character == 'N')) {
            beginFeedForm(FormMode::AddFeed, nullptr);
            return ModelCommand::None;
        }
        if (action == InputAction::Char && (character == 'r' || character == 'R')) {
            return ModelCommand::RefreshSelectedFeed;
        }
        if (action == InputAction::Esc || action == InputAction::Back) {
            screen_ = Screen::AllFeeds;
        }
        return ModelCommand::None;
    }

    if (screen_ == Screen::ManageFeeds) {
        if (action == InputAction::Up || action == InputAction::Down) {
            moveSelection(manageSelection_, catalog_.feedCount(),
                          action == InputAction::Up ? -1 : 1);
            return ModelCommand::None;
        }
        if (action == InputAction::Enter ||
            (action == InputAction::Char && (character == 'e' || character == 'E'))) {
            const Feed* selected = selectedManageFeed();
            if (selected) beginFeedForm(FormMode::EditFeed, selected);
            else setStatus("NO FEED SELECTED", true);
            return ModelCommand::None;
        }
        if (action == InputAction::Char && (character == 'n' || character == 'N')) {
            beginFeedForm(FormMode::AddFeed, nullptr);
            return ModelCommand::None;
        }
        if (action == InputAction::Char && (character == 'd' || character == 'D')) {
            beginDeleteFeed();
            return ModelCommand::None;
        }
        if (action == InputAction::Char && (character == 'r' || character == 'R')) {
            return ModelCommand::RefreshSelectedFeed;
        }
        if (action == InputAction::Esc || action == InputAction::Back) {
            screen_ = Screen::AllFeeds;
        }
        return ModelCommand::None;
    }

    if (screen_ == Screen::ArticleReader) {
        if (action == InputAction::Char && ctrl) {
            // M5Cardputer reports the shifted matrix layer for Ctrl chords:
            // Ctrl+'-' arrives as '_' and Ctrl+'=' as '+'. Match both forms so
            // the same shortcuts also work from BLE keyboards and host tests.
            if (character == '_' || character == '-') {
                if (articleTextScale_ > kArticleTextScaleMin) --articleTextScale_;
            } else if (character == '+' || character == '=') {
                if (articleTextScale_ < kArticleTextScaleMax) ++articleTextScale_;
            }
        } else if (action == InputAction::Up) {
            scrollArticle(-1);
        } else if (action == InputAction::Down) {
            scrollArticle(1);
        } else if (action == InputAction::Left) {
            moveArticleCursor(-1, true);
        } else if (action == InputAction::Right) {
            moveArticleCursor(1, true);
        } else if (action == InputAction::Esc || action == InputAction::Back) {
            screen_ = Screen::AllFeeds;
        }
        return ModelCommand::None;
    }

    const size_t visibleArticles = visibleArticleCount();
    if (visibleArticles > 0) {
        if (action == InputAction::Up) {
            moveArticleCursor(-1, false);
        } else if (action == InputAction::Down) {
            moveArticleCursor(1, false);
        } else if (action == InputAction::Left) {
            moveArticleCursor(-1, true);
        } else if (action == InputAction::Right) {
            moveArticleCursor(1, true);
        } else if (action == InputAction::Enter) {
            openCurrentArticle();
        } else if (action == InputAction::Char && (character == 'n' || character == 'N')) {
            beginFeedForm(FormMode::AddFeed, nullptr);
        } else if (action == InputAction::Char && (character == 'r' || character == 'R')) {
            return ModelCommand::RefreshAll;
        } else if (action == InputAction::Esc || action == InputAction::Back) {
            if (listReturnScreen_ == Screen::Categories) {
                screen_ = Screen::Categories;
                return ModelCommand::None;
            }
            if (listReturnScreen_ == Screen::FeedSelection) {
                if (activeFeed_ >= 0) {
                    feedSelection_ = static_cast<size_t>(activeFeed_);
                }
                screen_ = Screen::FeedSelection;
                return ModelCommand::None;
            }
            return ModelCommand::ExitToLauncher;
        }
        return ModelCommand::None;
    }

    if (action == InputAction::Up) {
        moveFeedCursor(-1);
    } else if (action == InputAction::Down) {
        moveFeedCursor(1);
    } else if (action == InputAction::Enter) {
        const Feed* selected = visibleFeed(feedCursor_);
        const int16_t selectedIndex =
            selected ? catalog_.findFeedIndex(selected->id) : -1;
        if (selectedIndex >= 0) {
            activeCategory_ = kNoFilter;
            activeFeed_ = selectedIndex;
            articleCursor_ = 0;
            feedCursor_ = 0;
            listReturnScreen_ = Screen::FeedSelection;
            resetArticleReadingPosition();
        }
    } else if (action == InputAction::Char && (character == 'r' || character == 'R') &&
               activeFeed_ >= 0) {
        return ModelCommand::RefreshSelectedFeed;
    } else if (action == InputAction::Char && (character == 'n' || character == 'N')) {
        beginFeedForm(FormMode::AddFeed, nullptr);
    } else if (action == InputAction::Esc || action == InputAction::Back) {
        if (listReturnScreen_ == Screen::Categories) {
            screen_ = Screen::Categories;
            return ModelCommand::None;
        }
        if (listReturnScreen_ == Screen::FeedSelection) {
            if (activeFeed_ >= 0) {
                feedSelection_ = static_cast<size_t>(activeFeed_);
            }
            screen_ = Screen::FeedSelection;
            return ModelCommand::None;
        }
        return ModelCommand::ExitToLauncher;
    }
    return ModelCommand::None;
}

ModelCommand RssReaderModel::handleKey(const InputEvent& event) {
    if (pendingSave_) return ModelCommand::None;

    if (isMenuChord(event)) {
        menuOpen_ = !menuOpen_;
        menuNotice_[0] = '\0';
        return ModelCommand::None;
    }

    InputAction action = event.action;
    if (action == InputAction::Tab) {
        return ModelCommand::ToggleDisplayFocus;
    }

    if (action == InputAction::Char && (menuOpen_ || !isTextEntryActive())) {
        switch (event.ch) {
            case ';': action = InputAction::Up; break;
            case '.': action = InputAction::Down; break;
            case ',': action = InputAction::Left; break;
            case '/': action = InputAction::Right; break;
            default: break;
        }
    }

    if (menuOpen_) return handleMenuKey(action);
    return handleScreenKey(action, event.ch, event.ctrl);
}

void RssReaderModel::finishPendingSave() {
    const PendingKind completed = pendingKind_;
    pendingSave_ = false;
    pendingKind_ = PendingKind::None;

    if (completed == PendingKind::AddFeed || completed == PendingKind::EditFeed) {
        const int16_t index = catalog_.findFeedIndex(pendingFeedId_);
        manageSelection_ = index >= 0 ? static_cast<size_t>(index) : 0;
        screen_ = Screen::ManageFeeds;
        setStatus(completed == PendingKind::AddFeed ? "[OK] FEED ADDED"
                                                    : "[OK] FEED UPDATED",
                  false);
    } else if (completed == PendingKind::DeleteFeed) {
        if (activeFeed_ == confirmFeedIndex_) {
            activeFeed_ = kNoFilter;
        } else if (activeFeed_ > confirmFeedIndex_ && activeFeed_ >= 0) {
            --activeFeed_;
        }
        screen_ = Screen::ManageFeeds;
        clampSelections();
        setStatus("[OK] FEED DELETED", false);
    } else if (completed == PendingKind::ImportOpml) {
        screen_ = Screen::OpmlResult;
        opmlResultToBrowser_ = false;
        menuOpen_ = false;
        opmlError_[0] = '\0';
        char message[64] = {0};
        std::snprintf(message, sizeof(message), "[OK] IMPORTED %u FEEDS",
                      static_cast<unsigned>(opmlImportedCount_));
        setStatus("[OK]", message + 5, false);
    } else if (completed == PendingKind::AddCategory ||
               completed == PendingKind::RenameCategory) {
        categorySelection_ = pendingCategoryIndex_ + 2;
        screen_ = Screen::Categories;
        setStatus(completed == PendingKind::AddCategory ? "[OK] CATEGORY ADDED"
                                                        : "[OK] CATEGORY RENAMED",
                  false);
    } else if (completed == PendingKind::DeleteCategory) {
        if (activeCategory_ == confirmCategoryIndex_) {
            activeCategory_ = kNoFilter;
        } else if (activeCategory_ > confirmCategoryIndex_) {
            --activeCategory_;
        }
        categorySelection_ = 1;
        screen_ = Screen::Categories;
        clampSelections();
        char message[64] = {0};
        std::snprintf(message, sizeof(message), "[OK] DELETED / %u MOVED TO UNCAT",
                      static_cast<unsigned>(pendingMovedFeeds_));
        setStatus(message, false);
    }
    menuNotice_[0] = '\0';
    feedForm_.error[0] = '\0';
    categoryForm_.error[0] = '\0';
}

void RssReaderModel::persistenceSucceeded() {
    if (!pendingSave_) return;
    finishPendingSave();
}

void RssReaderModel::persistenceFailed(const char* message) {
    if (!pendingSave_) return;
    catalog_ = rollbackCatalog_;
    pendingSave_ = false;
    pendingKind_ = PendingKind::None;
    const char* error = message && message[0] ? message : "CONFIGURATION SAVE FAILED";
    if (screen_ == Screen::FeedForm) {
        copyText(feedForm_.error, sizeof(feedForm_.error), error);
    } else if (screen_ == Screen::CategoryForm) {
        copyText(categoryForm_.error, sizeof(categoryForm_.error), error);
    } else if (screen_ == Screen::OpmlConfirm) {
        copyText(opmlError_, sizeof(opmlError_), error);
        opmlCreatedCategories_ = 0;
        opmlImportedCount_ = 0;
        setStatus(error, true);
    } else {
        setStatus(error, true);
    }
    clampSelections();
}

}  // namespace rss_reader
}  // namespace cardputer_os
