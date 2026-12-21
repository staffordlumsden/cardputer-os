#pragma once

#include <cstddef>
#include <cstdint>

#include "ArticleCache.h"
#include "ArticleTextLayout.h"
#include "OpmlParser.h"
#include "RssConfigStore.h"
#include "RssCatalog.h"

namespace cardputer_os {
namespace rss_reader {

enum class Screen : uint8_t {
    AllFeeds = 0,
    Categories,
    FeedSelection,
    ManageFeeds,
    ArticleReader,
    FeedForm,
    CategoryForm,
    DeleteConfirm,
    OpmlBrowser,
    OpmlPreview,
    OpmlMapping,
    OpmlConfirm,
    OpmlResult,
};

enum class InputAction : uint8_t {
    None = 0,
    Char,
    Up,
    Down,
    Left,
    Right,
    Enter,
    Back,
    Esc,
    Tab,
};

struct InputEvent {
    InputAction action = InputAction::None;
    char ch = 0;
    bool fn = false;
    bool ctrl = false;
    bool shift = false;
    bool isRepeat = false;
};

enum class ModelCommand : uint8_t {
    None = 0,
    ToggleDisplayFocus,
    ExitToLauncher,
    SaveConfiguration,
    RefreshAll,
    RefreshSelectedFeed,
    OpmlListDirectory,
    OpmlOpenFile,
};

enum class FormMode : uint8_t {
    AddFeed = 0,
    EditFeed,
    AddCategory,
    RenameCategory,
};

enum class FormField : uint8_t {
    Url = 0,
    Name,
    Category,
    CategoryName,
};

enum class ConfirmKind : uint8_t {
    Feed = 0,
    Category,
};

class RssReaderModel {
public:
    static constexpr size_t kMaxArticles = kRssMaxIndexArticles;
    static constexpr size_t kMenuCount = 9;
    static constexpr int16_t kNoFilter = -1;
    static constexpr int16_t kUncategorisedFilter = -2;
    static constexpr size_t kMaxOpmlBrowserEntries = 32;
    static constexpr int16_t kOpmlMapNewCategory = -2;
    static constexpr int16_t kOpmlMapUncategorised = RssCatalog::kUncategorised;

    void clearCatalog();
    void restoreCatalog(const RssCatalog& catalog);
    RssCatalog& mutableCatalog() { return catalog_; }
    const RssCatalog& catalog() const { return catalog_; }

    int16_t addArticle(const char* title, int16_t feedIndex, const char* date);
    void replaceArticleSummaries(const ArticleSummary* summaries, size_t count);
    void upsertArticleSummaries(const ArticleSummary* summaries, size_t count);
    ArticleSummary* mutableArticleSummaries() { return articles_; }
    void setArticleSummaryCount(size_t count);
    void clearArticleSummaries() {
        articleCount_ = 0;
        articleCursor_ = 0;
        contentArticleId_ = 0;
        articleScrollAnchor_ = 0;
        readingArticleId_ = 0;
    }
    const Feed* feedForArticle(const ArticleSummary& article) const;
    bool setCurrentArticleContent(const CachedArticle& content);
    const CachedArticle* currentArticleContent() const;
    bool markArticleRead(uint64_t articleId, bool read = true);
    uint8_t articleTextScale() const { return articleTextScale_; }
    size_t articleScrollAnchor() const { return articleScrollAnchor_; }
    void setArticleViewport(size_t columns, size_t rows);

    Screen screen() const { return screen_; }
    bool menuOpen() const { return menuOpen_; }
    size_t menuSelection() const { return menuSelection_; }
    const char* menuNotice() const { return menuNotice_; }
    const char* statusText() const { return status_; }
    bool statusIsError() const { return statusIsError_; }
    bool pendingSave() const { return pendingSave_; }

    size_t categoryCount() const { return catalog_.categoryCount(); }
    const Category& category(size_t index) const { return catalog_.category(index); }
    size_t feedCount() const { return catalog_.feedCount(); }
    const Feed& feed(size_t index) const { return catalog_.feed(index); }
    size_t articleCount() const { return articleCount_; }
    const ArticleSummary& article(size_t index) const { return articles_[index]; }
    const ArticleSummary* articleSummaries() const { return articles_; }
    bool applyRetrievedTitle(uint32_t feedId, const char* title);
    bool restoreFeedName(uint32_t feedId, const char* name, bool autoName);

    size_t categoryRowCount() const { return catalog_.categoryCount() + 2; }
    const char* categoryRowLabel(size_t row) const;
    size_t categoryRowFeedCount(size_t row) const;
    size_t categoryRowArticleCount(size_t row) const;
    size_t categoryFeedCount(int16_t categoryIndex) const;
    size_t categoryArticleCount(int16_t categoryIndex) const;
    size_t feedArticleCount(size_t feedIndex) const;

    size_t selectedCategoryRow() const { return categorySelection_; }
    size_t selectedFeedRow() const { return feedSelection_; }
    size_t selectedArticleCursor() const { return articleCursor_; }
    size_t selectedFeedCursor() const { return feedCursor_; }
    size_t manageFeedSelection() const { return manageSelection_; }
    const Feed* selectedManageFeed() const;
    const Feed* selectedFeedForRefresh() const;
    int16_t activeCategoryIndex() const { return activeCategory_; }
    int16_t activeFeedIndex() const { return activeFeed_; }
    const char* filterLabel() const;
    const char* filterKindLabel() const;

    size_t visibleArticleCount() const;
    const ArticleSummary* visibleArticle(size_t cursor) const;
    const ArticleSummary* currentArticle() const;
    size_t visibleFeedCount() const;
    const Feed* visibleFeed(size_t cursor) const;

    FormMode formMode() const { return feedForm_.mode; }
    FormMode categoryFormMode() const { return categoryForm_.mode; }
    FormField formField() const { return feedForm_.field; }
    const char* formUrl() const { return feedForm_.url.text; }
    size_t formUrlCursor() const { return feedForm_.url.cursor; }
    const char* formName() const { return feedForm_.name.text; }
    size_t formNameCursor() const { return feedForm_.name.cursor; }
    int16_t formCategoryIndex() const { return feedForm_.categoryIndex; }
    size_t formCategoryOptionCount() const { return catalog_.categoryCount() + 1; }
    const char* formCategoryOptionLabel(size_t option) const;
    const char* formError() const;
    const char* categoryFormName() const { return categoryForm_.name.text; }
    size_t categoryFormCursor() const { return categoryForm_.name.cursor; }
    const char* categoryFormError() const { return categoryForm_.error; }

    ConfirmKind confirmKind() const { return confirmKind_; }
    size_t confirmSelection() const { return confirmSelection_; }
    const char* confirmFeedName() const { return confirmFeed_.name; }
    const char* confirmFeedUrl() const { return confirmFeed_.url; }
    const char* confirmCategoryName() const { return confirmCategoryName_; }
    size_t confirmCategoryFeedCount() const { return confirmCategoryFeedCount_; }

    const char* opmlDirectory() const { return opmlDirectory_; }
    size_t opmlEntryCount() const { return opmlEntryCount_; }
    const RssDirectoryEntry* opmlEntries() const { return opmlEntries_; }
    RssDirectoryEntry* mutableOpmlEntries() { return opmlEntries_; }
    size_t selectedOpmlEntry() const { return opmlEntrySelection_; }
    bool opmlBrowserTruncated() const { return opmlBrowserTruncated_; }
    void setOpmlBrowserEntries(size_t count, bool truncated);
    void opmlListingFailed(const char* message);
    const char* opmlSourcePath() const { return opmlSourcePath_; }
    const char* opmlError() const { return opmlError_; }
    const OpmlImportData& opmlData() const { return opmlData_; }
    OpmlImportData* mutableOpmlData() { return &opmlData_; }
    void opmlParseCompleted(const char* path, OpmlParseError error);
    void opmlFileFailed(const char* message);

    size_t selectedOpmlPreviewRow() const { return opmlPreviewSelection_; }
    const OpmlSubscription* selectedOpmlSubscription() const;
    size_t opmlGroupCount() const { return opmlData_.groupCount; }
    const char* opmlGroupName(size_t index) const;
    int16_t opmlGroupDestination(size_t index) const;
    const char* opmlGroupDestinationLabel(size_t index,
                                          char* output,
                                          size_t capacity) const;
    size_t selectedOpmlGroup() const { return opmlGroupSelection_; }
    size_t opmlConfirmSelection() const { return opmlConfirmSelection_; }
    size_t opmlPlannedNewCategories() const;
    size_t opmlImportedCount() const { return opmlImportedCount_; }
    size_t opmlDuplicateSkipped() const { return opmlDuplicateSkipped_; }
    size_t opmlInvalidCount() const { return opmlInvalidCount_; }
    size_t opmlCapacitySkipped() const { return opmlCapacitySkipped_; }
    size_t opmlCreatedCategories() const { return opmlCreatedCategories_; }
    bool opmlResultToBrowser() const { return opmlResultToBrowser_; }

    static const char* menuItemLabel(size_t index);

    ModelCommand handleKey(const InputEvent& event);
    void persistenceSucceeded();
    void persistenceFailed(const char* message);
    void setStorageStatus(const char* message, bool isError);

private:
    enum class PendingKind : uint8_t {
        None = 0,
        AddFeed,
        EditFeed,
        DeleteFeed,
        AddCategory,
        RenameCategory,
        DeleteCategory,
        ImportOpml,
    };

    struct TextBuffer {
        char text[kRssMaxUrl + 1] = {0};
        size_t length = 0;
        size_t cursor = 0;
    };

    struct FeedFormState {
        FormMode mode = FormMode::AddFeed;
        FormField field = FormField::Url;
        uint32_t feedId = 0;
        TextBuffer url;
        TextBuffer name;
        int16_t categoryIndex = -1;
        char error[64] = {0};
    };

    struct CategoryFormState {
        FormMode mode = FormMode::AddCategory;
        size_t categoryIndex = 0;
        TextBuffer name;
        char error[64] = {0};
    };

    bool isMenuChord(const InputEvent& event) const;
    bool isTextEntryActive() const;
    ModelCommand handleMenuKey(InputAction action);
    ModelCommand handleScreenKey(InputAction action, char character, bool ctrl);
    ModelCommand handleFeedFormKey(InputAction action, char character);
    ModelCommand handleCategoryFormKey(InputAction action, char character);
    ModelCommand handleDeleteConfirmKey(InputAction action);
    ModelCommand submitFeedForm();
    ModelCommand submitCategoryForm();
    ModelCommand confirmCheckedAction();

    void moveSelection(size_t& selection, size_t count, int direction);
    void moveArticleCursor(int direction, bool wrap);
    void moveFeedCursor(int direction);
    void scrollArticle(int direction);
    void resetArticleReadingPosition();
    void openCurrentArticle();
    void resetFiltersAndCursors();
    void clampSelections();
    void setStatus(const char* message, bool isError);
    void setStatus(const char* prefix, const char* message, bool isError);
    void beginFeedForm(FormMode mode, const Feed* feed);
    void beginCategoryForm(FormMode mode, size_t categoryIndex);
    void beginDeleteFeed();
    void beginDeleteCategory();
    void loadText(TextBuffer& buffer, const char* text, size_t capacity);
    bool insertCharacter(TextBuffer& buffer, char character, size_t capacity);
    bool backspaceCharacter(TextBuffer& buffer);
    void finishPendingSave();
    ModelCommand beginOpmlImport();
    ModelCommand handleOpmlBrowserKey(InputAction action, char character);
    ModelCommand handleOpmlPreviewKey(InputAction action);
    ModelCommand handleOpmlMappingKey(InputAction action);
    ModelCommand handleOpmlConfirmKey(InputAction action);
    ModelCommand handleOpmlResultKey(InputAction action);
    ModelCommand prepareOpmlImport();
    void closeOpmlWorkflow();
    void initialiseOpmlMappings();
    void cycleOpmlDestination(size_t groupIndex, int direction);
    int16_t findExistingCategory(const char* name) const;
    size_t findOpmlGroup(const char* name) const;
    size_t countOtherNewMappings(size_t groupIndex) const;
    void resetOpmlState();

    Screen screen_ = Screen::AllFeeds;
    bool menuOpen_ = false;
    size_t menuSelection_ = 0;
    char menuNotice_[64] = {0};
    char status_[64] = {0};
    bool statusIsError_ = false;

    RssCatalog catalog_;
    RssCatalog rollbackCatalog_;
    ArticleSummary articles_[kMaxArticles];
    size_t articleCount_ = 0;
    uint64_t contentArticleId_ = 0;
    CachedArticle articleContent_;

    size_t categorySelection_ = 0;
    size_t feedSelection_ = 0;
    size_t articleCursor_ = 0;
    size_t feedCursor_ = 0;
    size_t manageSelection_ = 0;
    int16_t activeCategory_ = kNoFilter;
    int16_t activeFeed_ = kNoFilter;
    Screen listReturnScreen_ = Screen::AllFeeds;
    uint8_t articleTextScale_ = kArticleTextScaleMin;
    size_t articleViewportColumns_ = 46;
    size_t articleViewportRows_ = 13;
    size_t articleScrollAnchor_ = 0;
    uint64_t readingArticleId_ = 0;

    FeedFormState feedForm_;
    CategoryFormState categoryForm_;
    ConfirmKind confirmKind_ = ConfirmKind::Feed;
    size_t confirmSelection_ = 0;
    Feed confirmFeed_;
    int16_t confirmFeedIndex_ = -1;
    char confirmCategoryName_[kRssMaxCategoryName + 1] = {0};
    size_t confirmCategoryFeedCount_ = 0;
    int16_t confirmCategoryIndex_ = -1;

    RssDirectoryEntry opmlEntries_[kMaxOpmlBrowserEntries];
    size_t opmlEntryCount_ = 0;
    size_t opmlEntrySelection_ = 0;
    bool opmlBrowserTruncated_ = false;
    char opmlDirectory_[kRssMaxSdPath + 1] = {0};
    char opmlSourcePath_[kRssMaxSdPath + 1] = {0};
    char opmlError_[64] = {0};
    Screen opmlReturnScreen_ = Screen::AllFeeds;
    OpmlImportData opmlData_;
    int16_t opmlMappings_[kOpmlMaxGroups] = {};
    int16_t opmlResolvedGroups_[kOpmlMaxGroups] = {};
    size_t opmlPreviewSelection_ = 0;
    size_t opmlGroupSelection_ = 0;
    size_t opmlConfirmSelection_ = 0;
    size_t opmlImportedCount_ = 0;
    size_t opmlDuplicateSkipped_ = 0;
    size_t opmlInvalidCount_ = 0;
    size_t opmlCapacitySkipped_ = 0;
    size_t opmlCreatedCategories_ = 0;
    bool opmlResultToBrowser_ = false;

    bool pendingSave_ = false;
    PendingKind pendingKind_ = PendingKind::None;
    uint32_t pendingFeedId_ = 0;
    size_t pendingCategoryIndex_ = 0;
    size_t pendingMovedFeeds_ = 0;
};

}  // namespace rss_reader
}  // namespace cardputer_os
