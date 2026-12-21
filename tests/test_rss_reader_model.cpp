#include <cassert>
#include <cstdio>
#include <cstring>

#include "RssReaderModel.h"

using namespace cardputer_os::rss_reader;

namespace {

InputEvent actionKey(InputAction action) {
    InputEvent event{};
    event.action = action;
    return event;
}

InputEvent charKey(char value, bool fn = false, bool ctrl = false) {
    InputEvent event{};
    event.action = InputAction::Char;
    event.ch = value;
    event.fn = fn;
    event.ctrl = ctrl;
    return event;
}

void typeString(RssReaderModel& model, const char* text) {
    for (size_t i = 0; text[i] != '\0'; ++i) {
        model.handleKey(charKey(text[i]));
    }
}

RssCatalog makeCatalog() {
    RssCatalog catalog;
    ConfigError error = ConfigError::None;
    assert(catalog.createCategory("TECHNOLOGY", error));
    assert(catalog.createCategory("NEWS", error));
    assert(catalog.addFeed("https://core.example/feed", "CORE OS UPDATES",
                           0, error, nullptr));
    assert(catalog.addFeed("https://hardware.example/feed", "HARDWARE NOTES",
                           0, error, nullptr));
    assert(catalog.addFeed("https://news.example/rss", "DAILY BRIEFING",
                           1, error, nullptr));
    return catalog;
}

void buildCatalog(RssReaderModel& model) {
    model.restoreCatalog(makeCatalog());
    assert(model.addArticle("FIRST ARTICLE", 0, "MON") == 0);
    assert(model.addArticle("SECOND ARTICLE", 1, "TUE") == 1);
    assert(model.addArticle("THIRD ARTICLE", 2, "WED") == 2);
}

void openMenu(RssReaderModel& model) {
    assert(model.handleKey(charKey('m', true)) == ModelCommand::None);
    assert(model.menuOpen());
}

void navigateMenuTo(RssReaderModel& model, size_t target) {
    while (model.menuSelection() != target) {
        model.handleKey(actionKey(InputAction::Down));
    }
}

void enterAddFeedForm(RssReaderModel& model) {
    openMenu(model);
    navigateMenuTo(model, 3);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    assert(!model.menuOpen());
    assert(model.screen() == Screen::FeedForm);
    assert(model.formMode() == FormMode::AddFeed);
}

void enterManageFeeds(RssReaderModel& model) {
    openMenu(model);
    navigateMenuTo(model, 4);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    assert(model.screen() == Screen::ManageFeeds);
}

void enterOpmlBrowser(RssReaderModel& model) {
    openMenu(model);
    navigateMenuTo(model, 6);
    assert(model.handleKey(actionKey(InputAction::Enter)) ==
           ModelCommand::OpmlListDirectory);
    assert(!model.menuOpen());
    assert(model.screen() == Screen::OpmlBrowser);
}

void addSubscription(OpmlImportData& data,
                     const char* title,
                     const char* url,
                     const char* group) {
    assert(data.subscriptionCount < kRssMaxFeeds);
    OpmlSubscription& subscription = data.subscriptions[data.subscriptionCount++];
    std::strcpy(subscription.title, title);
    std::strcpy(subscription.url, url);
    std::strcpy(subscription.groupName, group);
}

void addGroup(OpmlImportData& data, const char* group) {
    assert(data.groupCount < kOpmlMaxGroups);
    std::strcpy(data.groups[data.groupCount++], group);
}

void testFnMenuChordAndExactMenu() {
    RssReaderModel model;
    buildCatalog(model);

    model.handleKey(charKey('m'));
    assert(!model.menuOpen());
    model.handleKey(charKey('m', false, true));
    assert(!model.menuOpen());

    // M5Cardputer Fn+M is Char('m') with fn asserted, not Ctrl+M.
    model.handleKey(charKey('m', true));
    assert(model.menuOpen());
    assert(std::strcmp(RssReaderModel::menuItemLabel(0), "ALL FEEDS") == 0);
    assert(std::strcmp(RssReaderModel::menuItemLabel(1), "CATEGORIES") == 0);
    assert(std::strcmp(RssReaderModel::menuItemLabel(2), "SELECT FEED") == 0);
    assert(std::strcmp(RssReaderModel::menuItemLabel(3), "ADD FEED") == 0);
    assert(std::strcmp(RssReaderModel::menuItemLabel(4), "MANAGE FEEDS") == 0);
    assert(std::strcmp(RssReaderModel::menuItemLabel(5), "REFRESH") == 0);
    assert(std::strcmp(RssReaderModel::menuItemLabel(6), "IMPORT OPML") == 0);
    assert(std::strcmp(RssReaderModel::menuItemLabel(7), "SETTINGS") == 0);
    assert(std::strcmp(RssReaderModel::menuItemLabel(8), "EXIT TO ADV CONSOLE") == 0);

    model.handleKey(charKey('M', true));
    assert(!model.menuOpen());
}

void testImplicitUncategorisedFilter() {
    RssCatalog catalog = makeCatalog();
    ConfigError error = ConfigError::None;
    assert(catalog.addFeed("https://uncat.example/feed", "UNFILED",
                           RssCatalog::kUncategorised, error, nullptr));
    RssReaderModel model;
    model.restoreCatalog(catalog);

    openMenu(model);
    navigateMenuTo(model, 1);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::Categories);
    model.handleKey(actionKey(InputAction::Down));
    assert(model.selectedCategoryRow() == 1);
    assert(std::strcmp(model.categoryRowLabel(1), "UNCATEGORISED") == 0);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.activeCategoryIndex() == RssReaderModel::kUncategorisedFilter);
    assert(model.visibleFeedCount() == 1);
    assert(std::strcmp(model.visibleFeed(0)->name, "UNFILED") == 0);
    assert(std::strcmp(model.filterLabel(), "UNCATEGORISED") == 0);
}

void testCategoryAndFeedFilters() {
    RssReaderModel model;
    buildCatalog(model);

    openMenu(model);
    navigateMenuTo(model, 1);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::Categories);
    assert(model.categoryRowCount() == 4);  // All, Uncategorised, two user groups.
    assert(model.categoryFeedCount(0) == 2);
    assert(model.categoryArticleCount(0) == 2);
    assert(model.categoryRowFeedCount(1) == 0);

    model.handleKey(actionKey(InputAction::Down));
    model.handleKey(actionKey(InputAction::Down));
    assert(model.selectedCategoryRow() == 2);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::AllFeeds);
    assert(model.activeCategoryIndex() == 0);
    assert(model.visibleArticleCount() == 2);
    assert(std::strcmp(model.filterKindLabel(), "CATEGORY") == 0);

    openMenu(model);
    navigateMenuTo(model, 2);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::FeedSelection);
    assert(model.handleKey(charKey('r')) == ModelCommand::RefreshSelectedFeed);
    model.handleKey(actionKey(InputAction::Down));
    assert(model.selectedFeedRow() == 1);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::AllFeeds);
    assert(model.activeFeedIndex() == 1);
    assert(model.visibleArticleCount() == 1);
    assert(std::strcmp(model.filterLabel(), "HARDWARE NOTES") == 0);

    openMenu(model);
    navigateMenuTo(model, 0);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.activeCategoryIndex() == RssReaderModel::kNoFilter);
    assert(model.activeFeedIndex() == RssReaderModel::kNoFilter);
    assert(model.visibleArticleCount() == 3);
    assert(model.visibleFeedCount() == 3);
    assert(model.handleKey(charKey('r')) == ModelCommand::RefreshAll);
}

void testArticleNavigationAndReaderState() {
    RssReaderModel model;
    buildCatalog(model);
    assert(model.currentArticle() != nullptr);
    assert(std::strcmp(model.currentArticle()->title, "FIRST ARTICLE") == 0);

    model.handleKey(actionKey(InputAction::Down));
    assert(model.selectedArticleCursor() == 1);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::ArticleReader);
    assert(std::strcmp(model.currentArticle()->title, "SECOND ARTICLE") == 0);

    model.handleKey(actionKey(InputAction::Right));
    assert(std::strcmp(model.currentArticle()->title, "THIRD ARTICLE") == 0);
    model.handleKey(actionKey(InputAction::Right));
    assert(std::strcmp(model.currentArticle()->title, "FIRST ARTICLE") == 0);
    model.handleKey(actionKey(InputAction::Left));
    assert(std::strcmp(model.currentArticle()->title, "THIRD ARTICLE") == 0);

    model.handleKey(charKey('m', true));
    assert(model.menuOpen());
    model.handleKey(charKey('m', true));
    assert(!model.menuOpen());
    assert(model.screen() == Screen::ArticleReader);

    model.handleKey(actionKey(InputAction::Esc));
    assert(model.screen() == Screen::AllFeeds);
}

void testArticleReaderZoomScrollAndPositionPreservation() {
    RssReaderModel model;
    buildCatalog(model);
    model.setArticleViewport(12, 3);
    model.handleKey(actionKey(InputAction::Down));
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::ArticleReader);
    assert(std::strcmp(model.currentArticle()->title, "SECOND ARTICLE") == 0);

    CachedArticle content;
    content.summary = *model.currentArticle();
    std::strcpy(content.text,
               "alpha beta gamma delta epsilon zeta eta theta iota kappa "
               "lambda mu nu xi omicron pi rho sigma tau upsilon phi chi psi omega "
               "long words remain navigable without a framebuffer");
    assert(model.setCurrentArticleContent(content));
    assert(model.articleScrollAnchor() == 0);
    assert(model.articleTextScale() == 1);

    model.handleKey(actionKey(InputAction::Down));
    const size_t firstScroll = model.articleScrollAnchor();
    assert(firstScroll > 0);
    model.handleKey(actionKey(InputAction::Down));
    assert(model.articleScrollAnchor() > firstScroll);

    model.handleKey(charKey('m', true));
    assert(model.menuOpen());
    const size_t menuAnchor = model.articleScrollAnchor();
    const uint8_t menuScale = model.articleTextScale();
    assert(model.handleKey(charKey('+', false, true)) == ModelCommand::None);
    assert(model.articleTextScale() == menuScale);
    model.handleKey(actionKey(InputAction::Down));
    model.handleKey(charKey('m', true));
    assert(!model.menuOpen());
    assert(model.screen() == Screen::ArticleReader);
    assert(model.articleScrollAnchor() == menuAnchor);

    const size_t zoomAnchor = model.articleScrollAnchor();
    model.handleKey(charKey('+', false, true));
    assert(model.articleTextScale() == 2);
    assert(model.articleScrollAnchor() == zoomAnchor);
    model.handleKey(charKey('=', false, true));
    assert(model.articleTextScale() == 3);
    assert(model.articleScrollAnchor() == zoomAnchor);
    model.handleKey(charKey('+', false, true));
    assert(model.articleTextScale() == 3);
    model.handleKey(charKey('_', false, true));
    assert(model.articleTextScale() == 2);
    model.handleKey(charKey('-', false, true));
    assert(model.articleTextScale() == 1);
    model.handleKey(charKey('_', false, true));
    assert(model.articleTextScale() == 1);

    model.setArticleViewport(12, 3);
    for (int i = 0; i < 100; ++i) model.handleKey(actionKey(InputAction::Down));
    const size_t bottom = model.articleScrollAnchor();
    model.handleKey(actionKey(InputAction::Down));
    assert(model.articleScrollAnchor() == bottom);
    model.handleKey(actionKey(InputAction::Up));
    assert(model.articleScrollAnchor() < bottom);

    const size_t beforeSwitch = model.articleScrollAnchor();
    assert(beforeSwitch > 0);
    model.handleKey(actionKey(InputAction::Right));
    assert(std::strcmp(model.currentArticle()->title, "THIRD ARTICLE") == 0);
    assert(model.articleScrollAnchor() == 0);
    assert(model.currentArticleContent() == nullptr);

    model.handleKey(actionKey(InputAction::Esc));
    assert(model.screen() == Screen::AllFeeds);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::ArticleReader);
    assert(model.articleScrollAnchor() == 0);
}

void testBackNavigationPreservesCategoryAndFeedContext() {
    RssReaderModel model;
    buildCatalog(model);

    openMenu(model);
    navigateMenuTo(model, 1);
    model.handleKey(actionKey(InputAction::Enter));
    while (model.selectedCategoryRow() != 2) {
        model.handleKey(actionKey(InputAction::Down));
    }
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::AllFeeds);
    assert(model.activeCategoryIndex() == 0);
    model.handleKey(actionKey(InputAction::Esc));
    assert(model.screen() == Screen::Categories);
    assert(model.selectedCategoryRow() == 2);

    openMenu(model);
    navigateMenuTo(model, 2);
    model.handleKey(actionKey(InputAction::Enter));
    model.handleKey(actionKey(InputAction::Down));
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::AllFeeds);
    assert(model.activeFeedIndex() == 1);
    model.handleKey(actionKey(InputAction::Esc));
    assert(model.screen() == Screen::FeedSelection);
    assert(model.selectedFeedRow() == 1);
}

void testFeedTextEntrySaveEditAndDelete() {
    RssReaderModel model;
    enterAddFeedForm(model);

    // Printable characters are inserted directly. Ctrl+; arrives as Char(':')
    // from KeyboardManager, so the form never depends on a desktop shortcut.
    typeString(model, "https://feeds.example.com/rss.xml");
    assert(std::strcmp(model.formUrl(), "https://feeds.example.com/rss.xml") == 0);

    // Fn+M works over a text form and closing it preserves the draft.
    model.handleKey(charKey('m', true));
    assert(model.menuOpen());
    model.handleKey(charKey('m', true));
    assert(!model.menuOpen());
    assert(model.screen() == Screen::FeedForm);
    assert(std::strcmp(model.formUrl(), "https://feeds.example.com/rss.xml") == 0);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    typeString(model, "EXAMPLE RSS");
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    assert(model.formField() == FormField::Category);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::SaveConfiguration);
    assert(model.pendingSave());
    const uint32_t stableId = model.catalog().feed(0).id;
    model.persistenceSucceeded();
    assert(!model.pendingSave());
    assert(model.screen() == Screen::ManageFeeds);
    assert(model.feedCount() == 1);
    assert(model.catalog().feed(0).id == stableId);
    assert(std::strstr(model.statusText(), "[OK] FEED ADDED") != nullptr);

    enterManageFeeds(model);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    assert(model.screen() == Screen::FeedForm);
    assert(model.formMode() == FormMode::EditFeed);
    assert(model.handleKey(actionKey(InputAction::Down)) == ModelCommand::None);
    assert(model.formField() == FormField::Name);
    for (int i = 0; i < 11; ++i) model.handleKey(actionKey(InputAction::Back));
    assert(std::strlen(model.formName()) == 0);
    typeString(model, "RENAMED FEED");
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);  // to category
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::SaveConfiguration);
    model.persistenceSucceeded();
    assert(model.feedCount() == 1);
    assert(model.catalog().feed(0).id == stableId);
    assert(std::strcmp(model.catalog().feed(0).name, "RENAMED FEED") == 0);

    assert(model.handleKey(charKey('d')) == ModelCommand::None);
    assert(model.screen() == Screen::DeleteConfirm);
    assert(model.confirmSelection() == 0);  // Destructive action defaults to Cancel.
    assert(model.handleKey(actionKey(InputAction::Esc)) == ModelCommand::None);
    assert(model.screen() == Screen::ManageFeeds);
    assert(model.feedCount() == 1);

    assert(model.handleKey(charKey('d')) == ModelCommand::None);
    assert(model.handleKey(actionKey(InputAction::Right)) == ModelCommand::None);
    assert(model.confirmSelection() == 1);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::SaveConfiguration);
    model.persistenceSucceeded();
    assert(model.feedCount() == 0);
    assert(model.screen() == Screen::ManageFeeds);
}

void testDuplicateAndPersistenceFailureRollback() {
    RssReaderModel model;
    model.restoreCatalog(makeCatalog());

    enterAddFeedForm(model);
    typeString(model, "HTTPS://CORE.EXAMPLE:443/feed#duplicate");
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    assert(model.screen() == Screen::FeedForm);
    assert(std::strstr(model.formError(), "ALREADY SUBSCRIBED") != nullptr);
    assert(model.feedCount() == 3);
    model.handleKey(actionKey(InputAction::Esc));

    enterAddFeedForm(model);
    typeString(model, "https://new.example/feed");
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::SaveConfiguration);
    assert(model.feedCount() == 4);
    model.persistenceFailed("[ERR] SD WRITE FAILED");
    assert(model.feedCount() == 3);
    assert(model.screen() == Screen::FeedForm);
    assert(std::strstr(model.formError(), "WRITE FAILED") != nullptr);
}

void addCategoryThroughUi(RssReaderModel& model, const char* name) {
    assert(model.screen() == Screen::Categories);
    assert(model.handleKey(charKey('n')) == ModelCommand::None);
    assert(model.screen() == Screen::CategoryForm);
    typeString(model, name);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::SaveConfiguration);
    model.persistenceSucceeded();
    assert(model.screen() == Screen::Categories);
}

void testFiveCategoryLimitRenameAndDeletionPreservesFeeds() {
    RssReaderModel model;
    openMenu(model);
    navigateMenuTo(model, 1);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::Categories);

    addCategoryThroughUi(model, "ONE");
    addCategoryThroughUi(model, "TWO");
    addCategoryThroughUi(model, "THREE");
    addCategoryThroughUi(model, "FOUR");
    addCategoryThroughUi(model, "FIVE");
    assert(model.categoryCount() == 5);

    model.handleKey(charKey('n'));
    assert(model.screen() == Screen::Categories);
    assert(std::strstr(model.statusText(), "LIMIT 5") != nullptr);

    // Rename the currently selected fifth category.
    model.handleKey(charKey('e'));
    assert(model.screen() == Screen::CategoryForm);
    for (int i = 0; i < 4; ++i) model.handleKey(actionKey(InputAction::Back));
    typeString(model, "FINAL");
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::SaveConfiguration);
    model.persistenceSucceeded();
    assert(std::strcmp(model.category(4).name, "FINAL") == 0);

    // Add a feed assigned to the first category, then delete that category.
    enterAddFeedForm(model);
    typeString(model, "https://category.example/feed");
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    // Category field starts at Uncategorised. Move right to category ONE.
    assert(model.handleKey(actionKey(InputAction::Right)) == ModelCommand::None);
    assert(model.formCategoryIndex() == 0);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::SaveConfiguration);
    model.persistenceSucceeded();
    assert(model.feedCount() == 1);
    assert(model.catalog().feed(0).categoryIndex == 0);

    openMenu(model);
    navigateMenuTo(model, 1);
    model.handleKey(actionKey(InputAction::Enter));
    while (model.selectedCategoryRow() != 2) {
        model.handleKey(actionKey(InputAction::Down));
    }
    model.handleKey(charKey('d'));
    assert(model.screen() == Screen::DeleteConfirm);
    assert(model.confirmCategoryFeedCount() == 1);
    model.handleKey(actionKey(InputAction::Right));
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::SaveConfiguration);
    model.persistenceSucceeded();
    assert(model.categoryCount() == 4);
    assert(model.feedCount() == 1);
    assert(model.catalog().feed(0).categoryIndex == RssCatalog::kUncategorised);
    assert(std::strstr(model.statusText(), "MOVED TO UNCAT") != nullptr);
}

void testCategoryDeletePersistenceFailureRollsBack() {
    RssReaderModel model;
    model.restoreCatalog(makeCatalog());
    openMenu(model);
    navigateMenuTo(model, 1);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::Categories);
    while (model.selectedCategoryRow() != 2) {
        model.handleKey(actionKey(InputAction::Down));
    }
    model.handleKey(charKey('d'));
    model.handleKey(actionKey(InputAction::Right));
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::SaveConfiguration);
    assert(model.categoryCount() == 1);
    assert(model.catalog().feed(0).categoryIndex == RssCatalog::kUncategorised);

    model.persistenceFailed("[ERR] CONFIGURATION REPLACE FAILED");
    assert(model.categoryCount() == 2);
    assert(model.catalog().feed(0).categoryIndex == 0);
    assert(model.catalog().feed(1).categoryIndex == 0);
    assert(model.screen() == Screen::DeleteConfirm);
    assert(std::strstr(model.statusText(), "REPLACE FAILED") != nullptr);
}

void testArticleSummaryMergeReadStateAndContent() {
    RssReaderModel model;
    model.restoreCatalog(makeCatalog());
    ArticleSummary summaries[2];
    summaries[0].id = 9001;
    summaries[0].feedId = model.catalog().feed(0).id;
    std::strcpy(summaries[0].title, "CACHED ONE");
    std::strcpy(summaries[0].link, "https://example.com/one");
    std::strcpy(summaries[0].published, "2026-11-27");
    summaries[1].id = 9002;
    summaries[1].feedId = model.catalog().feed(1).id;
    std::strcpy(summaries[1].title, "CACHED TWO");
    std::strcpy(summaries[1].link, "https://example.com/two");
    std::strcpy(summaries[1].published, "2026-11-26");
    model.upsertArticleSummaries(summaries, 2);
    assert(model.articleCount() == 2);
    assert(model.visibleArticleCount() == 2);
    assert(model.article(0).id == 9001);
    assert(model.article(1).id == 9002);

    CachedArticle content;
    content.summary = *model.currentArticle();
    const uint64_t selectedId = content.summary.id;
    std::strcpy(content.text, "Offline article text.");
    assert(model.setCurrentArticleContent(content));
    assert(model.currentArticleContent() != nullptr);
    assert(std::strcmp(model.currentArticleContent()->text, "Offline article text.") == 0);
    assert(model.markArticleRead(selectedId));
    assert(model.currentArticle()->read);

    summaries[0].read = true;
    std::strcpy(summaries[0].title, "CACHED ONE UPDATED");
    model.upsertArticleSummaries(summaries, 1);
    assert(model.articleCount() == 2);
    assert(std::strcmp(model.article(0).title, "CACHED ONE UPDATED") == 0);
}

void testRefreshPreservesOpenArticleIdentity() {
    RssReaderModel model;
    model.restoreCatalog(makeCatalog());
    ArticleSummary summaries[2];
    summaries[0].id = 9001;
    summaries[0].feedId = model.catalog().feed(0).id;
    std::strcpy(summaries[0].title, "OPEN ARTICLE");
    summaries[1].id = 9002;
    summaries[1].feedId = model.catalog().feed(1).id;
    std::strcpy(summaries[1].title, "SECOND ARTICLE");
    model.upsertArticleSummaries(summaries, 2);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::ArticleReader);
    assert(model.currentArticle()->id == 9001);

    ArticleSummary fresh;
    fresh.id = 8999;
    fresh.feedId = model.catalog().feed(2).id;
    std::strcpy(fresh.title, "NEWER REFRESHED ARTICLE");
    model.upsertArticleSummaries(&fresh, 1);
    assert(model.articleCount() == 3);
    assert(model.article(0).id == 8999);
    assert(model.screen() == Screen::ArticleReader);
    assert(model.currentArticle() != nullptr);
    assert(model.currentArticle()->id == 9001);
}

void testNoArticlesBrowseFeeds() {
    RssReaderModel model;
    model.restoreCatalog(makeCatalog());
    assert(model.visibleArticleCount() == 0);
    assert(model.visibleFeedCount() == 3);
    assert(std::strcmp(model.visibleFeed(0)->name, "CORE OS UPDATES") == 0);
    model.handleKey(actionKey(InputAction::Down));
    assert(model.selectedFeedCursor() == 1);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::AllFeeds);
    assert(model.activeFeedIndex() == 1);
    assert(model.visibleFeedCount() == 1);
    assert(std::strcmp(model.filterLabel(), "HARDWARE NOTES") == 0);
    model.handleKey(actionKey(InputAction::Esc));
    assert(model.screen() == Screen::FeedSelection);
    assert(model.selectedFeedRow() == 1);
}

void testMenuRefreshImportAndExit() {
    RssReaderModel model;
    buildCatalog(model);

    assert(model.handleKey(actionKey(InputAction::Tab)) == ModelCommand::ToggleDisplayFocus);

    openMenu(model);
    navigateMenuTo(model, 5);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::RefreshAll);
    assert(!model.menuOpen());
    openMenu(model);
    navigateMenuTo(model, 6);
    assert(model.handleKey(actionKey(InputAction::Enter)) ==
           ModelCommand::OpmlListDirectory);
    assert(model.screen() == Screen::OpmlBrowser);
    model.handleKey(actionKey(InputAction::Back));
    assert(model.screen() == Screen::AllFeeds);
    assert(!model.menuOpen());

    openMenu(model);
    navigateMenuTo(model, 8);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::ExitToLauncher);
    assert(!model.menuOpen());
    assert(model.handleKey(actionKey(InputAction::Esc)) == ModelCommand::ExitToLauncher);
}

void testOpmlBrowserNavigationAndSelection() {
    RssReaderModel model;
    buildCatalog(model);
    enterOpmlBrowser(model);
    model.opmlListingFailed("SD CARD NOT MOUNTED");
    assert(model.screen() == Screen::OpmlBrowser);
    assert(model.statusIsError());
    assert(model.opmlEntryCount() == 0);

    RssDirectoryEntry* entries = model.mutableOpmlEntries();
    entries[0] = RssDirectoryEntry{};
    std::strcpy(entries[0].name, "feeds");
    entries[0].isDirectory = true;
    entries[1] = RssDirectoryEntry{};
    std::strcpy(entries[1].name, "curated.opml");
    entries[1].isDirectory = false;
    model.setOpmlBrowserEntries(2, false);
    assert(model.selectedOpmlEntry() == 0);

    assert(model.handleKey(actionKey(InputAction::Enter)) ==
           ModelCommand::OpmlListDirectory);
    assert(std::strcmp(model.opmlDirectory(), "/feeds") == 0);
    assert(model.handleKey(actionKey(InputAction::Esc)) ==
           ModelCommand::OpmlListDirectory);
    assert(std::strcmp(model.opmlDirectory(), "/") == 0);

    entries = model.mutableOpmlEntries();
    entries[0] = RssDirectoryEntry{};
    std::memset(entries[0].name, 'a', 100);
    std::strcpy(entries[0].name + 100, ".opml");
    entries[0].isDirectory = false;
    model.setOpmlBrowserEntries(1, false);
    assert(model.handleKey(actionKey(InputAction::Enter)) ==
           ModelCommand::OpmlOpenFile);
    assert(std::strlen(model.opmlSourcePath()) == 106);
    assert(std::strcmp(model.opmlSourcePath() + 101, ".opml") == 0);

    model.handleKey(actionKey(InputAction::Esc));
    assert(model.screen() == Screen::AllFeeds);
}

void testOpmlPreviewMappingAndImport() {
    RssReaderModel model;
    enterOpmlBrowser(model);
    OpmlImportData* data = model.mutableOpmlData();
    addGroup(*data, "NEWS");
    addGroup(*data, "TECH");
    addSubscription(*data, "Daily News", "https://news.example/feed", "NEWS");
    addSubscription(*data, "Tech Notes", "https://tech.example/feed", "TECH");
    data->feedOutlineCount = 2;
    model.opmlParseCompleted("/curated.opml", OpmlParseError::None);
    assert(model.screen() == Screen::OpmlPreview);
    assert(model.opmlData().subscriptionCount == 2);
    assert(model.opmlData().groupCount == 2);

    model.handleKey(actionKey(InputAction::Down));
    assert(model.selectedOpmlPreviewRow() == 1);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::OpmlMapping);
    assert(model.opmlPlannedNewCategories() == 2);
    assert(model.opmlGroupDestination(0) == RssReaderModel::kOpmlMapNewCategory);

    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    assert(model.screen() == Screen::OpmlConfirm);
    assert(model.opmlConfirmSelection() == 0);
    model.handleKey(actionKey(InputAction::Right));
    assert(model.opmlConfirmSelection() == 1);
    assert(model.handleKey(actionKey(InputAction::Enter)) ==
           ModelCommand::SaveConfiguration);
    assert(model.pendingSave());
    assert(model.categoryCount() == 2);
    assert(model.feedCount() == 2);

    model.persistenceSucceeded();
    assert(model.screen() == Screen::OpmlResult);
    assert(model.opmlImportedCount() == 2);
    assert(model.opmlCreatedCategories() == 2);
    assert(model.categoryCount() == 2);
    assert(model.feedCount() == 2);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    assert(model.screen() == Screen::AllFeeds);
}

void testOpmlMappingKeepsFiveCategoryLimit() {
    RssReaderModel model;
    RssCatalog catalog;
    ConfigError error = ConfigError::None;
    assert(catalog.createCategory("ONE", error));
    assert(catalog.createCategory("TWO", error));
    assert(catalog.createCategory("THREE", error));
    model.restoreCatalog(catalog);
    enterOpmlBrowser(model);

    OpmlImportData* data = model.mutableOpmlData();
    addGroup(*data, "GROUP A");
    addGroup(*data, "GROUP B");
    addGroup(*data, "GROUP C");
    addSubscription(*data, "A", "https://a.example/feed", "GROUP A");
    addSubscription(*data, "B", "https://b.example/feed", "GROUP B");
    addSubscription(*data, "C", "https://c.example/feed", "GROUP C");
    data->feedOutlineCount = 3;
    model.opmlParseCompleted("/groups.opml", OpmlParseError::None);
    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::OpmlMapping);
    assert(model.opmlPlannedNewCategories() == 2);
    assert(model.opmlGroupDestination(0) == RssReaderModel::kOpmlMapNewCategory);
    assert(model.opmlGroupDestination(1) == RssReaderModel::kOpmlMapNewCategory);
    assert(model.opmlGroupDestination(2) == RssReaderModel::kOpmlMapUncategorised);

    // Map the first group to an existing category, releasing one new-category
    // slot, then map the third group to the newly available slot.
    model.handleKey(actionKey(InputAction::Left));
    assert(model.opmlGroupDestination(0) == 2);
    assert(model.selectedOpmlGroup() == 0);
    model.handleKey(actionKey(InputAction::Down));
    model.handleKey(actionKey(InputAction::Down));
    assert(model.selectedOpmlGroup() == 2);
    model.handleKey(actionKey(InputAction::Left));
    assert(model.opmlGroupDestination(2) == RssReaderModel::kOpmlMapNewCategory);
    assert(model.opmlPlannedNewCategories() == 2);
    assert(model.categoryCount() + model.opmlPlannedNewCategories() <= 5);

    model.handleKey(actionKey(InputAction::Enter));
    assert(model.screen() == Screen::OpmlConfirm);
    model.handleKey(actionKey(InputAction::Right));
    assert(model.handleKey(actionKey(InputAction::Enter)) ==
           ModelCommand::SaveConfiguration);
    model.persistenceSucceeded();
    assert(model.screen() == Screen::OpmlResult);
    assert(model.categoryCount() == 5);
    assert(model.feedCount() == 3);
    assert(model.opmlCreatedCategories() == 2);
}

void testOpmlImportPersistenceFailureRollsBack() {
    RssReaderModel model;
    enterOpmlBrowser(model);
    OpmlImportData* data = model.mutableOpmlData();
    addGroup(*data, "NEW GROUP");
    addSubscription(*data, "Feed", "https://rollback.example/feed", "NEW GROUP");
    data->feedOutlineCount = 1;
    model.opmlParseCompleted("/rollback.opml", OpmlParseError::None);
    model.handleKey(actionKey(InputAction::Enter));
    model.handleKey(actionKey(InputAction::Enter));
    model.handleKey(actionKey(InputAction::Right));
    assert(model.handleKey(actionKey(InputAction::Enter)) ==
           ModelCommand::SaveConfiguration);
    assert(model.categoryCount() == 1);
    assert(model.feedCount() == 1);

    model.persistenceFailed("[ERR] SD WRITE FAILED");
    assert(model.screen() == Screen::OpmlConfirm);
    assert(model.categoryCount() == 0);
    assert(model.feedCount() == 0);
    assert(std::strstr(model.opmlError(), "WRITE FAILED") != nullptr);
}

void testOpmlNoNewFeedsKeepsAccurateSummary() {
    RssReaderModel model;
    enterOpmlBrowser(model);
    OpmlImportData* data = model.mutableOpmlData();
    data->feedOutlineCount = 4;
    data->duplicateCount = 2;
    data->invalidCount = 1;
    data->capacitySkippedCount = 1;
    model.opmlParseCompleted("/duplicates.opml", OpmlParseError::None);
    assert(model.screen() == Screen::OpmlResult);
    assert(!model.statusIsError());
    assert(model.opmlImportedCount() == 0);
    assert(model.opmlDuplicateSkipped() == 2);
    assert(model.opmlInvalidCount() == 1);
    assert(model.opmlCapacitySkipped() == 1);
    assert(model.handleKey(actionKey(InputAction::Enter)) == ModelCommand::None);
    assert(model.screen() == Screen::OpmlBrowser);
}

void testOpmlParseFailureShowsResult() {
    RssReaderModel model;
    enterOpmlBrowser(model);
    model.opmlFileFailed("MALFORMED OPML XML");
    assert(model.screen() == Screen::OpmlResult);
    assert(model.statusIsError());
    assert(std::strstr(model.opmlError(), "MALFORMED") != nullptr);
    assert(model.opmlResultToBrowser());
    assert(model.handleKey(actionKey(InputAction::Esc)) == ModelCommand::None);
    assert(model.screen() == Screen::OpmlBrowser);
}


void testTextCursorInsertionAndBackspace() {
    RssReaderModel model;
    enterAddFeedForm(model);
    typeString(model, "ac");
    assert(model.handleKey(actionKey(InputAction::Left)) == ModelCommand::None);
    typeString(model, "b");
    assert(std::strcmp(model.formUrl(), "abc") == 0);
    assert(model.handleKey(actionKey(InputAction::Back)) == ModelCommand::None);
    assert(std::strcmp(model.formUrl(), "ac") == 0);
    assert(model.screen() == Screen::FeedForm);
}

void testBareNavigationAliasesDoNotPolluteTextField() {
    RssReaderModel model;
    buildCatalog(model);
    model.handleKey(charKey('.'));
    assert(model.selectedArticleCursor() == 1);
    model.handleKey(charKey(';'));
    assert(model.selectedArticleCursor() == 0);

    enterAddFeedForm(model);
    typeString(model, "a.b;c/d");
    assert(std::strcmp(model.formUrl(), "a.b;c/d") == 0);
    assert(model.screen() == Screen::FeedForm);
}

}  // namespace

int main() {
    testFnMenuChordAndExactMenu();
    testImplicitUncategorisedFilter();
    testCategoryAndFeedFilters();
    testArticleNavigationAndReaderState();
    testArticleReaderZoomScrollAndPositionPreservation();
    testBackNavigationPreservesCategoryAndFeedContext();
    testFeedTextEntrySaveEditAndDelete();
    testDuplicateAndPersistenceFailureRollback();
    testFiveCategoryLimitRenameAndDeletionPreservesFeeds();
    testCategoryDeletePersistenceFailureRollsBack();
    testArticleSummaryMergeReadStateAndContent();
    testRefreshPreservesOpenArticleIdentity();
    testNoArticlesBrowseFeeds();
    testMenuRefreshImportAndExit();
    testOpmlBrowserNavigationAndSelection();
    testOpmlPreviewMappingAndImport();
    testOpmlMappingKeepsFiveCategoryLimit();
    testOpmlImportPersistenceFailureRollsBack();
    testOpmlNoNewFeedsKeepsAccurateSummary();
    testOpmlParseFailureShowsResult();
    testTextCursorInsertionAndBackspace();
    testBareNavigationAliasesDoNotPolluteTextField();
    std::printf("RSS Reader navigation C++ host tests passed!\n");
    return 0;
}
