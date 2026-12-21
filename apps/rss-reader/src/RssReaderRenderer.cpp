#include "RssReaderRenderer.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "ArticleTextLayout.h"

namespace cardputer_os {
namespace rss_reader {

namespace {

struct Palette {
    uint16_t peak;
    uint16_t main;
    uint16_t mid;
    uint16_t dim;
    uint16_t grid;
    uint16_t off;
    uint16_t black;
};

constexpr Palette kInternalPalette = {
    0xFE6C,  // PEAK
    0xFD80,  // MAIN
    0xC3C3,  // MID
    0x7A21,  // DIM
    0x3900,  // GRID
    0x0820,  // OFF
    0x0000,  // BLACK
};

// Physically calibrated warm amber mapping used by the launcher, Terminal and
// Markdown Editor for the external ILI9341 panel.
constexpr Palette kExternalPalette = {
    0xFC00,  // PEAK
    0xFB20,  // MAIN
    0xCA60,  // MID
    0x7980,  // DIM
    0x38C0,  // GRID
    0x0800,  // OFF
    0x0000,  // BLACK
};

void drawTruncated(LovyanGFX& display,
                   int x,
                   int y,
                   const char* text,
                   int maxWidth,
                   uint16_t foreground,
                   uint16_t background,
                   float scale = 1.0f) {
    if (!text || maxWidth < 6) return;
    const int advance = static_cast<int>(6.0f * scale);
    const size_t maxChars = static_cast<size_t>(std::max(1, maxWidth / advance));
    char buffer[96] = {0};
    const size_t length = std::strlen(text);
    const size_t capacity = std::min(maxChars, sizeof(buffer) - 1);
    if (length <= capacity) {
        std::memcpy(buffer, text, length);
        buffer[length] = '\0';
    } else if (capacity >= 3) {
        std::memcpy(buffer, text, capacity - 2);
        buffer[capacity - 2] = '.';
        buffer[capacity - 1] = '.';
        buffer[capacity] = '\0';
    } else {
        std::memcpy(buffer, text, capacity);
        buffer[capacity] = '\0';
    }

    display.setFont(&fonts::Font0);
    display.setTextWrap(false);
    display.setTextSize(scale);
    display.setTextColor(foreground, background);
    display.setCursor(x, y);
    display.print(buffer);
}

void drawCentered(LovyanGFX& display,
                  int left,
                  int right,
                  int y,
                  const char* text,
                  uint16_t foreground,
                  uint16_t background,
                  float scale = 1.0f) {
    const int advance = static_cast<int>(6.0f * scale);
    const size_t length = text ? std::strlen(text) : 0;
    const int width = static_cast<int>(length) * advance;
    const int x = left + std::max(0, (right - left - width) / 2);
    drawTruncated(display, x, y, text, right - left, foreground, background, scale);
}

void copyArticleSlice(const char* text,
                        const ArticleTextLine& line,
                        char* output,
                        size_t capacity,
                        bool ellipsis = false) {
    if (!output || capacity == 0) return;
    output[0] = '\0';
    if (!text || line.length == 0) return;
    size_t length = std::min(line.length, capacity - 1);
    if (ellipsis && length + 2 < capacity && line.length + 2 < capacity) {
        std::memcpy(output, text + line.start, length);
        output[length++] = '.';
        output[length++] = '.';
        output[length] = '\0';
        return;
    }
    if (ellipsis && length >= 2) length -= 2;
    std::memcpy(output, text + line.start, length);
    if (ellipsis && capacity > 2) {
        output[length++] = '.';
        output[length++] = '.';
    }
    output[length] = '\0';
}

void drawArticleSlice(LovyanGFX& display,
                      int x,
                      int y,
                      const char* text,
                      const ArticleTextLine& line,
                      float scale,
                      uint16_t foreground,
                      uint16_t background,
                      bool ellipsis = false) {
    if (!text || line.length == 0) return;
    char buffer[64] = {0};
    copyArticleSlice(text, line, buffer, sizeof(buffer), ellipsis);
    display.setFont(&fonts::Font0);
    display.setTextWrap(false);
    display.setTextSize(scale);
    display.setTextColor(foreground, background);
    display.setCursor(x, y);
    display.print(buffer);
}

size_t drawWrappedArticleBlock(LovyanGFX& display,
                               int x,
                               int y,
                               int width,
                               int lineHeight,
                               const char* text,
                               size_t maxLines,
                               uint8_t scale,
                               uint16_t foreground,
                               uint16_t background) {
    if (!text || text[0] == '\0' || maxLines == 0) return 0;
    const size_t columns = articleColumnsForWidth(width, scale);
    size_t drawn = 0;
    ArticleTextLine line;
    while (drawn < maxLines && articleLineAt(text, columns, drawn, line)) {
        ArticleTextLine following;
        const bool more = articleLineAt(text, columns, drawn + 1, following);
        drawArticleSlice(display, x, y + static_cast<int>(drawn) * lineHeight,
                         text, line, scale, foreground, background,
                         more && drawn + 1 == maxLines);
        ++drawn;
    }
    return drawn;
}

void drawArticleBody(LovyanGFX& display,
                     const RssReaderModel& model,
                     bool external,
                     uint8_t scale,
                     uint16_t foreground,
                     uint16_t background) {
    const CachedArticle* article = model.currentArticleContent();
    if (!article || article->text[0] == '\0') return;

    const ArticleTextViewport viewport = articleTextViewport(external, scale);
    const size_t firstLine = articleLineIndexForOffset(
        article->text, viewport.columns, model.articleScrollAnchor());
    ArticleTextLine line;
    for (size_t row = 0; row < viewport.rows; ++row) {
        if (!articleLineAt(article->text, viewport.columns, firstLine + row, line)) break;
        drawArticleSlice(display, viewport.x,
                         viewport.y + static_cast<int>(row) * viewport.lineHeight,
                         article->text, line, viewport.scale,
                         foreground, background);
    }
}

void formatArticlePosition(const RssReaderModel& model,
                           bool external,
                           char* output,
                           size_t capacity) {
    if (!output || capacity == 0) return;
    output[0] = '\0';
    const CachedArticle* article = model.currentArticleContent();
    if (!article || article->text[0] == '\0') {
        std::snprintf(output, capacity, "L--/--");
        return;
    }
    const ArticleTextViewport viewport =
        articleTextViewport(external, model.articleTextScale());
    const size_t total = articleLineCount(article->text, viewport.columns);
    if (total == 0) {
        std::snprintf(output, capacity, "L--/--");
        return;
    }
    const size_t current = articleLineIndexForOffset(
        article->text, viewport.columns, model.articleScrollAnchor());
    std::snprintf(output, capacity, "L%u/%u",
                  static_cast<unsigned>(std::min(current + 1, total)),
                  static_cast<unsigned>(total));
}

const char* feedCategoryLabel(const RssReaderModel& model, const Feed& feed) {
    if (feed.categoryIndex == RssCatalog::kUncategorised) return "UNCATEGORISED";
    if (feed.categoryIndex >= 0 &&
        static_cast<size_t>(feed.categoryIndex) < model.categoryCount()) {
        return model.category(feed.categoryIndex).name;
    }
    return "UNCATEGORISED";
}

const char* storageStateText(const RenderContext& context) {
    if (context.usbOwned) return "USB OWNED";
    return context.sdMounted ? "READY" : "NO SD CARD";
}

void drawExternalInputField(LovyanGFX& display,
                            const Palette& palette,
                            int x,
                            int y,
                            int width,
                            const char* label,
                            const char* text,
                            size_t cursor,
                            bool active,
                            const char* placeholder,
                            const char* hint,
                            bool showCursor = true) {
    drawTruncated(display, x, y, label, width, palette.mid, palette.off);
    const int boxY = y + 10;
    display.drawRect(x, boxY, width, 22, active ? palette.peak : palette.mid);
    if (active && hint) {
        drawTruncated(display, x + width - 82, y, hint, 82, palette.peak, palette.off);
    }
    const int textX = x + 5;
    const int textWidth = width - 10;
    const int maxChars = std::max(1, textWidth / 6);
    const size_t length = text ? std::strlen(text) : 0;
    const size_t start = cursor >= static_cast<size_t>(maxChars)
                             ? cursor - static_cast<size_t>(maxChars) + 1
                             : 0;
    char visible[64] = {0};
    size_t copyLength = length > start ? length - start : 0;
    copyLength = std::min<size_t>(copyLength, sizeof(visible) - 1);
    if (copyLength > 0) {
        std::memcpy(visible, text + start, copyLength);
        visible[copyLength] = '\0';
        drawTruncated(display, textX, boxY + 7, visible, textWidth,
                      palette.main, palette.off);
    } else if (placeholder) {
        drawTruncated(display, textX, boxY + 7, placeholder, textWidth,
                      palette.dim, palette.off);
    }
    if (active && showCursor) {
        const size_t cursorColumn = cursor - start;
        const int cursorX = textX + static_cast<int>(cursorColumn) * 6;
        display.fillRect(cursorX, boxY + 6, 5, 9, palette.peak);
    }
}


const char* externalFooter(Screen screen) {
    switch (screen) {
        case Screen::AllFeeds:
            return "UP/DN SEL ENT OPEN R REFRESH N NEW";
        case Screen::Categories:
            return "UP/DN SEL ENT N NEW E REN D DEL ESC";
        case Screen::FeedSelection:
            return "UP/DN SEL ENT FILTER R REF N NEW ESC";
        case Screen::ManageFeeds:
            return "UP/DN ENT EDIT R REF D DEL N NEW ESC";
        case Screen::ArticleReader:
            return "UP/DN SCROLL L/R ART CTRL-_/= SIZE ESC";
        case Screen::OpmlBrowser:
            return "UP/DN SELECT ENT OPEN R LIST ESC UP";
        case Screen::OpmlPreview:
            return "UP/DN REVIEW ENT MAP CATS ESC BACK";
        case Screen::OpmlMapping:
            return "UP/DN GROUP L/R TARGET ENT REVIEW ESC";
        case Screen::OpmlConfirm:
            return "L/R SELECT ENTER IMPORT ESC BACK";
        case Screen::OpmlResult:
            return "ENTER OR ESC RETURN TO ALL FEEDS";
        default:
            return "Fn+M MENU";
    }
}

const char* internalFooter(Screen screen) {
    switch (screen) {
        case Screen::AllFeeds:
            return "UP/DN ENT N/R";
        case Screen::Categories:
            return "UP/DN ENT N/E/D";
        case Screen::FeedSelection:
            return "UP/DN ENT N/R";
        case Screen::ManageFeeds:
            return "UP/DN ENT N/D/R";
        case Screen::ArticleReader:
            return "U/D L/R ^_= ESC";
        case Screen::OpmlBrowser:
            return "UP/DN ENT ESC";
        case Screen::OpmlPreview:
            return "UP/DN ENT ESC";
        case Screen::OpmlMapping:
            return "UP/DN L/R ENT";
        case Screen::OpmlConfirm:
            return "L/R ENT ESC";
        case Screen::OpmlResult:
            return "ENT/ESC RETURN";
        default:
            return "TAB FOCUS FnM";
    }
}

void drawExternalBase(LovyanGFX& display,
                      const Palette& palette,
                      const RenderContext& context,
                      const char* title) {
    display.fillScreen(palette.off);
    display.drawRect(0, 0, 320, 240,
                     context.externalFocused ? palette.peak : palette.mid);
    drawTruncated(display, 8, 5, title, 214, palette.peak, palette.off);
    const char* focusText = context.externalFocused ? "F:EXT W+" : "F:INT W+";
    if (!context.wifiConnected) {
        focusText = context.externalFocused ? "F:EXT W-" : "F:INT W-";
    }
    drawTruncated(display, 242, 5, focusText, 70, palette.mid, palette.off);
    display.drawFastHLine(1, 17, 318, palette.mid);
}

void drawExternalFooter(LovyanGFX& display,
                        const Palette& palette,
                        const char* text) {
    display.drawFastHLine(1, 222, 318, palette.mid);
    drawTruncated(display, 8, 228, text, 252, palette.main, palette.off);
    drawTruncated(display, 266, 228, "[TAB]", 46, palette.mid, palette.off);
}

void drawExternalPanel(LovyanGFX& display,
                       const Palette& palette,
                       int x,
                       int y,
                       int width,
                       int height,
                       const char* title) {
    display.drawRect(x, y, width, height, palette.mid);
    drawTruncated(display, x + 5, y + 5, title, width - 10, palette.main, palette.off);
    display.drawFastHLine(x + 3, y + 16, width - 6, palette.grid);
}

void renderExternalMenu(LovyanGFX& display,
                        const Palette& palette,
                        const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawExternalBase(display, palette, context, "RSS READER // MENU");
    drawExternalPanel(display, palette, 32, 24, 256, 192, "MAIN MENU");
    const int rowX = 38;
    const int rowWidth = 244;
    const int rowStart = 46;
    const int rowHeight = 16;
    for (size_t i = 0; i < RssReaderModel::kMenuCount; ++i) {
        const int y = rowStart + static_cast<int>(i) * rowHeight;
        const bool selected = i == model.menuSelection();
        if (selected) {
            display.fillRect(rowX, y - 1, rowWidth, 14, palette.main);
            display.drawRect(rowX, y - 1, rowWidth, 14, palette.peak);
        }
        char line[48] = {0};
        std::snprintf(line, sizeof(line), "%c %s", selected ? '>' : ' ',
                      RssReaderModel::menuItemLabel(i));
        drawTruncated(display, rowX + 5, y + 2, line, rowWidth - 10,
                      selected ? palette.black : palette.main,
                      selected ? palette.main : palette.off);
    }

    if (model.menuNotice()[0] != '\0') {
        drawTruncated(display, 40, 197, model.menuNotice(), 240, palette.peak, palette.off);
    } else {
        drawTruncated(display, 40, 197,
                      "PART 5 OPML IMPORT AND OFFLINE READER",
                      240, palette.mid, palette.off);
    }
    drawTruncated(display, 8, 228,
                  "UP/DN SELECT  ENTER ACTIVATE  Fn+M CLOSE",
                  300, palette.main, palette.off);
}

void renderExternalMain(LovyanGFX& display,
                        const Palette& palette,
                        const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    const size_t articleTotal = model.visibleArticleCount();
    const size_t feedTotal = model.visibleFeedCount();
    drawExternalBase(display, palette, context, "RSS READER // ALL FEEDS");
    drawExternalPanel(display, palette, 8, 24, 92, 192, "FEED CONTEXT");
    drawExternalPanel(display, palette, 108, 24, 204, 192,
                      articleTotal > 0 ? "ARTICLES" : "SUBSCRIPTIONS");

    char line[96] = {0};
    drawTruncated(display, 13, 46, model.filterKindLabel(), 80, palette.mid, palette.off);
    drawTruncated(display, 13, 59, model.filterLabel(), 80, palette.peak, palette.off);
    display.drawFastHLine(13, 72, 82, palette.grid);
    std::snprintf(line, sizeof(line), "CATS   %u", static_cast<unsigned>(model.categoryCount()));
    drawTruncated(display, 13, 79, line, 80, palette.main, palette.off);
    std::snprintf(line, sizeof(line), "FEEDS  %u", static_cast<unsigned>(model.feedCount()));
    drawTruncated(display, 13, 91, line, 80, palette.main, palette.off);
    std::snprintf(line, sizeof(line), "ARTS   %u", static_cast<unsigned>(articleTotal));
    drawTruncated(display, 13, 103, line, 80, palette.main, palette.off);
    display.drawFastHLine(13, 116, 82, palette.grid);
    std::snprintf(line, sizeof(line), "SD: %s", storageStateText(context));
    drawTruncated(display, 13, 123, line, 80,
                  context.sdMounted ? palette.main : palette.peak, palette.off);
    drawTruncated(display, 13, 136, context.wifiConnected ? "NET: ONLINE" : "NET: OFFLINE",
                  80, context.wifiConnected ? palette.main : palette.peak, palette.off);
    if (context.refreshing) {
        drawTruncated(display, 13, 149, "REFRESHING", 80, palette.peak, palette.off);
    } else if (model.statusText()[0] != '\0') {
        drawTruncated(display, 13, 149, model.statusText(), 80,
                      model.statusIsError() ? palette.peak : palette.mid, palette.off);
    } else {
        drawTruncated(display, 13, 149, "CONFIG", 80, palette.mid, palette.off);
    }
    drawTruncated(display, 13, 166, "Fn+M", 80, palette.peak, palette.off);
    drawTruncated(display, 13, 178, "OPENS MENU", 80, palette.main, palette.off);

    if (articleTotal > 0) {
        const int rows = model.statusText()[0] != '\0' ? 5 : 6;
        const size_t selected = std::min(model.selectedArticleCursor(), articleTotal - 1);
        const size_t first = selected >= static_cast<size_t>(rows) ? selected - rows + 1 : 0;
        for (int row = 0; row < rows; ++row) {
            const size_t index = first + static_cast<size_t>(row);
            if (index >= articleTotal) break;
            const ArticleSummary* article = model.visibleArticle(index);
            if (!article) continue;
            const int y = 43 + row * 28;
            const bool active = index == selected;
            const uint16_t background = active ? palette.main : palette.off;
            const uint16_t foreground = active ? palette.black : palette.main;
            const uint16_t secondary = active ? palette.black : palette.mid;
            if (active) {
                display.fillRect(113, y, 194, 26, background);
                display.drawRect(113, y, 194, 26, palette.peak);
            }
            drawTruncated(display, 118, y + 4, article->title, 184, foreground, background);
            const Feed* feed = model.feedForArticle(*article);
            if (!feed) continue;
            std::snprintf(line, sizeof(line), "%c %s  %s",
                          article->read ? ' ' : '*', feed->name, article->published);
            drawTruncated(display, 118, y + 15, line, 184, secondary, background);
        }
    } else if (feedTotal > 0 && model.activeFeedIndex() >= 0) {
        const Feed* feed = model.visibleFeed(0);
        drawCentered(display, 112, 308, 82,
                     feed ? feed->name : "NO ARTICLES",
                     palette.mid, palette.off);
        drawCentered(display, 112, 308, 104,
                     "NO CACHED ARTICLES", palette.peak, palette.off);
        drawCentered(display, 112, 308, 126,
                     "PRESS R TO REFRESH THIS FEED", palette.main, palette.off);
    } else if (feedTotal > 0) {
        const int rows = model.statusText()[0] != '\0' ? 5 : 6;
        const size_t selected = std::min(model.selectedFeedCursor(), feedTotal - 1);
        const size_t first = selected >= static_cast<size_t>(rows) ? selected - rows + 1 : 0;
        for (int row = 0; row < rows; ++row) {
            const size_t index = first + static_cast<size_t>(row);
            if (index >= feedTotal) break;
            const Feed* feed = model.visibleFeed(index);
            if (!feed) continue;
            const int y = 43 + row * 28;
            const bool active = index == selected;
            const uint16_t background = active ? palette.main : palette.off;
            const uint16_t foreground = active ? palette.black : palette.main;
            const uint16_t secondary = active ? palette.black : palette.mid;
            if (active) {
                display.fillRect(113, y, 194, 26, background);
                display.drawRect(113, y, 194, 26, palette.peak);
            }
            drawTruncated(display, 118, y + 3, feed->name, 184, foreground, background);
            std::snprintf(line, sizeof(line), "%s / #%lu",
                          feedCategoryLabel(model, *feed),
                          static_cast<unsigned long>(feed->id));
            drawTruncated(display, 118, y + 14, line, 184, secondary, background);
        }
    } else {
        drawCentered(display, 112, 308, 78, "NO FEED SUBSCRIPTIONS",
                     palette.mid, palette.off);
        drawCentered(display, 112, 308, 98, "PRESS N OR USE ADD FEED",
                     palette.dim, palette.off);
    }
    if (model.statusText()[0] != '\0') {
        drawTruncated(display, 113, 198, model.statusText(), 194,
                      model.statusIsError() ? palette.peak : palette.main, palette.off);
    }
    drawExternalFooter(display, palette, externalFooter(Screen::AllFeeds));
}

void renderExternalCategories(LovyanGFX& display,
                              const Palette& palette,
                              const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawExternalBase(display, palette, context, "RSS READER // CATEGORIES");
    drawExternalPanel(display, palette, 8, 24, 128, 192, "GROUPS");
    drawExternalPanel(display, palette, 144, 24, 168, 192, "DETAIL");

    const size_t count = model.categoryRowCount();
    const size_t selected = std::min(model.selectedCategoryRow(), count ? count - 1 : 0);
    const int rows = 8;
    const size_t first = selected >= static_cast<size_t>(rows) ? selected - rows + 1 : 0;
    for (int row = 0; row < rows; ++row) {
        const size_t index = first + static_cast<size_t>(row);
        if (index >= count) break;
        const bool active = index == selected;
        const int y = 45 + row * 19;
        if (active) {
            display.fillRect(12, y - 2, 120, 17, palette.main);
            display.drawRect(12, y - 2, 120, 17, palette.peak);
        }
        drawTruncated(display, 17, y + 1, model.categoryRowLabel(index), 108,
                      active ? palette.black : palette.main,
                      active ? palette.main : palette.off);
    }

    if (count > 0) {
        const char* label = model.categoryRowLabel(selected);
        char detail[48] = {0};
        drawTruncated(display, 154, 49, label, 148, palette.peak, palette.off);
        display.drawFastHLine(154, 64, 148, palette.grid);
        std::snprintf(detail, sizeof(detail), "FEEDS    %u",
                      static_cast<unsigned>(model.categoryRowFeedCount(selected)));
        drawTruncated(display, 154, 74, detail, 148, palette.main, palette.off);
        std::snprintf(detail, sizeof(detail), "ARTICLES %u",
                      static_cast<unsigned>(model.categoryRowArticleCount(selected)));
        drawTruncated(display, 154, 88, detail, 148, palette.main, palette.off);
        if (selected == 0) {
            drawTruncated(display, 154, 113, "EVERY SUBSCRIPTION", 148, palette.mid, palette.off);
            drawTruncated(display, 154, 125, "ENTER TO BROWSE", 148, palette.mid, palette.off);
        } else if (selected == 1) {
            drawTruncated(display, 154, 113, "IMPLICIT GROUP", 148, palette.mid, palette.off);
            drawTruncated(display, 154, 125, "CANNOT RENAME/DELETE", 148, palette.dim, palette.off);
        } else {
            std::snprintf(detail, sizeof(detail), "CATEGORY %u / 5",
                          static_cast<unsigned>(selected - 1));
            drawTruncated(display, 154, 113, detail, 148, palette.mid, palette.off);
            drawTruncated(display, 154, 125, "ENTER TO BROWSE", 148, palette.mid, palette.off);
        }
        drawTruncated(display, 154, 150, "N NEW  E RENAME", 148, palette.main, palette.off);
        drawTruncated(display, 154, 162, "D DELETE", 148, palette.main, palette.off);
        if (model.statusText()[0] != '\0') {
            drawTruncated(display, 154, 186, model.statusText(), 148,
                          model.statusIsError() ? palette.peak : palette.mid, palette.off);
        }
    }
    drawExternalFooter(display, palette, externalFooter(Screen::Categories));
}

void renderExternalFeedSelection(LovyanGFX& display,
                                 const Palette& palette,
                                 const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawExternalBase(display, palette, context, "RSS READER // SELECT FEED");
    drawExternalPanel(display, palette, 8, 24, 304, 192, "SAVED FEEDS");
    const size_t count = model.feedCount();
    if (count == 0) {
        drawCentered(display, 16, 304, 78, "NO FEEDS CONFIGURED",
                     palette.mid, palette.off);
        drawCentered(display, 16, 304, 98, "PRESS N OR USE ADD FEED",
                     palette.dim, palette.off);
        drawExternalFooter(display, palette, externalFooter(Screen::FeedSelection));
        return;
    }

    const size_t selected = std::min(model.selectedFeedRow(), count - 1);
    const int rows = 8;
    size_t first = selected >= static_cast<size_t>(rows) ? selected - rows + 1 : 0;
    for (int row = 0; row < rows; ++row) {
        const size_t index = first + static_cast<size_t>(row);
        if (index >= count) break;
        const Feed& feed = model.feed(index);
        const bool active = index == selected;
        const int y = 44 + row * 21;
        const uint16_t background = active ? palette.main : palette.off;
        const uint16_t foreground = active ? palette.black : palette.main;
        const uint16_t secondary = active ? palette.black : palette.mid;
        if (active) {
            display.fillRect(12, y - 2, 296, 19, background);
            display.drawRect(12, y - 2, 296, 19, palette.peak);
        }
        drawTruncated(display, 18, y + 1, feed.name, 202, foreground, background);
        drawTruncated(display, 225, y + 1, feedCategoryLabel(model, feed), 78,
                      secondary, background);
        char detail[24] = {0};
        std::snprintf(detail, sizeof(detail), "#%lu %uA",
                      static_cast<unsigned long>(feed.id),
                      static_cast<unsigned>(model.feedArticleCount(index)));
        drawTruncated(display, 245, y + 10, detail, 58, secondary, background);
    }
    drawExternalFooter(display, palette, externalFooter(Screen::FeedSelection));
}

void drawExternalArticleViewportContent(LovyanGFX& display,
                                        const Palette& palette,
                                        const RenderContext& context,
                                        const ArticleSummary& article) {
    const RssReaderModel& model = *context.model;
    const uint8_t scale = model.articleTextScale();
    const CachedArticle* cached = model.currentArticleContent();
    if (!cached) {
        if (context.refreshing) {
            drawCentered(display, 20, 300, 108, "REFRESHING / CACHE PRESERVED",
                         palette.main, palette.off);
            drawCentered(display, 20, 300, 126, "CACHED BODY IS NOT AVAILABLE YET",
                         palette.dim, palette.off);
        } else if (!context.wifiConnected) {
            drawCentered(display, 20, 300, 108, "OFFLINE / NO CACHED BODY",
                         palette.peak, palette.off);
            drawCentered(display, 20, 300, 126, "OPEN THE MENU TO REFRESH WHEN ONLINE",
                         palette.dim, palette.off);
        } else {
            drawCentered(display, 20, 300, 108, "NO CACHED ARTICLE BODY",
                         palette.main, palette.off);
            drawCentered(display, 20, 300, 126, "USE REFRESH IN THE MAIN MENU",
                         palette.dim, palette.off);
        }
    } else if (cached->text[0] == '\0') {
        drawCentered(display, 20, 300, 108, "EMPTY ARTICLE BODY",
                     palette.main, palette.off);
    } else {
        drawArticleBody(display, model, true, scale, palette.main, palette.off);
    }

    char state[40] = {0};
    std::snprintf(state, sizeof(state), "%s  %uX",
                  article.read ? "READ" : "UNREAD",
                  static_cast<unsigned>(scale));
    drawTruncated(display, 20, 199, state, 92, palette.peak, palette.off);

    const char* status = model.statusText()[0] != '\0'
                             ? model.statusText()
                             : (context.wifiConnected ? "NET: ONLINE" : "NET: OFFLINE");
    drawTruncated(display, 118, 199, status, 112,
                  model.statusIsError() || !context.wifiConnected
                      ? palette.peak : palette.mid,
                  palette.off);

    char position[24] = {0};
    formatArticlePosition(model, true, position, sizeof(position));
    drawTruncated(display, 244, 199, position, 56, palette.mid, palette.off);
}

void renderExternalArticleReader(LovyanGFX& display,
                                 const Palette& palette,
                                 const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawExternalBase(display, palette, context, "RSS READER // ARTICLE");
    drawExternalPanel(display, palette, 8, 24, 304, 192, "ARTICLE READER");

    const ArticleSummary* article = model.currentArticle();
    if (!article) {
        drawCentered(display, 16, 304, 82, "NO ARTICLE SELECTED",
                     palette.mid, palette.off);
        drawCentered(display, 16, 304, 102, "ESC RETURNS TO THE ARTICLE LIST",
                     palette.dim, palette.off);
        drawExternalFooter(display, palette, externalFooter(Screen::ArticleReader));
        return;
    }

    const uint8_t scale = model.articleTextScale();
    drawWrappedArticleBlock(display, 20, 43, 280, 8, article->title, 2, 1,
                            palette.peak, palette.off);

    char category[64] = {0};
    const Feed* feed = model.feedForArticle(*article);
    std::snprintf(category, sizeof(category), "CAT: %s",
                  feed ? feedCategoryLabel(model, *feed) : "UNCATEGORISED");
    drawTruncated(display, 20, 61, category, 216, palette.mid, palette.off);

    char index[16] = {0};
    const size_t count = model.visibleArticleCount();
    const size_t selected = std::min(model.selectedArticleCursor(),
                                     count ? count - 1 : 0);
    std::snprintf(index, sizeof(index), "%02u/%02u",
                  static_cast<unsigned>(selected + 1),
                  static_cast<unsigned>(count));
    drawTruncated(display, 244, 61, index, 56, palette.peak, palette.off);

    char feedLine[64] = {0};
    std::snprintf(feedLine, sizeof(feedLine), "FEED: %s",
                  feed ? feed->name : "UNKNOWN FEED");
    drawTruncated(display, 20, 72, feedLine, 180, palette.main, palette.off);
    const char* published = article->published[0] ? article->published : "DATE --";
    drawTruncated(display, 206, 72, published, 94, palette.mid, palette.off);
    display.drawFastHLine(20, 83, 280, palette.mid);

    drawExternalArticleViewportContent(display, palette, context, *article);
    drawExternalFooter(display, palette, externalFooter(Screen::ArticleReader));
}

void renderExternalManageFeeds(LovyanGFX& display,
                                 const Palette& palette,
                                 const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawExternalBase(display, palette, context, "RSS READER // MANAGE FEEDS");
    drawExternalPanel(display, palette, 8, 24, 154, 192, "SUBSCRIPTIONS");
    drawExternalPanel(display, palette, 170, 24, 142, 192, "FEED DETAIL");

    const size_t count = model.feedCount();
    if (count == 0) {
        drawCentered(display, 14, 156, 75, "NO FEEDS", palette.mid, palette.off);
        drawCentered(display, 14, 156, 95, "N NEW", palette.dim, palette.off);
        drawCentered(display, 176, 306, 75, "ADD A FEED", palette.mid, palette.off);
        drawCentered(display, 176, 306, 95, "TO BEGIN", palette.dim, palette.off);
    } else {
        const size_t selected = std::min(model.manageFeedSelection(), count - 1);
        const int rows = 8;
        const size_t first = selected >= static_cast<size_t>(rows) ? selected - rows + 1 : 0;
        for (int row = 0; row < rows; ++row) {
            const size_t index = first + static_cast<size_t>(row);
            if (index >= count) break;
            const Feed& feed = model.feed(index);
            const bool active = index == selected;
            const int y = 44 + row * 19;
            if (active) {
                display.fillRect(12, y - 2, 146, 17, palette.main);
                display.drawRect(12, y - 2, 146, 17, palette.peak);
            }
            drawTruncated(display, 17, y + 1, feed.name, 136,
                          active ? palette.black : palette.main,
                          active ? palette.main : palette.off);
        }

        const Feed& selectedFeed = model.feed(selected);
        char detail[80] = {0};
        drawTruncated(display, 178, 48, selectedFeed.name, 126, palette.peak, palette.off);
        std::snprintf(detail, sizeof(detail), "ID  #%lu",
                      static_cast<unsigned long>(selectedFeed.id));
        drawTruncated(display, 178, 64, detail, 126, palette.mid, palette.off);
        std::snprintf(detail, sizeof(detail), "CAT %s",
                      feedCategoryLabel(model, selectedFeed));
        drawTruncated(display, 178, 78, detail, 126, palette.main, palette.off);
        drawTruncated(display, 178, 98, "URL", 126, palette.mid, palette.off);
        drawTruncated(display, 178, 110, selectedFeed.url, 126, palette.main, palette.off);
        std::snprintf(detail, sizeof(detail), "ARTICLES %u",
                      static_cast<unsigned>(model.feedArticleCount(selected)));
        drawTruncated(display, 178, 136, detail, 126, palette.main, palette.off);
        drawTruncated(display, 178, 158, "ENTER EDIT", 126, palette.main, palette.off);
        drawTruncated(display, 178, 170, "D DELETE", 126, palette.main, palette.off);
        if (model.statusText()[0] != '\0') {
            drawTruncated(display, 178, 194, model.statusText(), 126,
                          model.statusIsError() ? palette.peak : palette.mid, palette.off);
        }
    }
    drawExternalFooter(display, palette, externalFooter(Screen::ManageFeeds));
}

void renderExternalFeedForm(LovyanGFX& display,
                            const Palette& palette,
                            const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    const bool editing = model.formMode() == FormMode::EditFeed;
    drawExternalBase(display, palette, context,
                     editing ? "RSS READER // EDIT FEED" : "RSS READER // ADD FEED");
    drawExternalPanel(display, palette, 8, 24, 304, 192, "SUBSCRIPTION");

    drawExternalInputField(display, palette, 20, 44, 280, "FEED URL",
                           model.formUrl(), model.formUrlCursor(),
                           model.formField() == FormField::Url,
                           "https://example.com/feed.xml",
                           "CTRL+; = :");
    drawExternalInputField(display, palette, 20, 91, 280, "DISPLAY NAME",
                           model.formName(), model.formNameCursor(),
                           model.formField() == FormField::Name,
                           "AUTO FROM URL",
                           "OPTIONAL");
    const size_t categoryOption =
        model.formCategoryIndex() == RssCatalog::kUncategorised
            ? 0
            : static_cast<size_t>(model.formCategoryIndex() + 1);
    drawExternalInputField(display, palette, 20, 138, 280, "CATEGORY",
                           model.formCategoryOptionLabel(categoryOption), 0,
                           model.formField() == FormField::Category,
                           "UNCATEGORISED", "LEFT/RIGHT", false);

    if (model.formError()[0] != '\0') {
        drawTruncated(display, 20, 177, model.formError(), 280,
                      palette.peak, palette.off);
    } else {
        drawTruncated(display, 20, 177,
                      "ENTER SAVES FROM CATEGORY FIELD. ESC CANCELS.",
                      280, palette.dim, palette.off);
    }
    drawExternalFooter(display, palette,
                       "UP/DN FIELD L/R EDIT ENT NEXT/SAVE ESC");
}

void renderExternalCategoryForm(LovyanGFX& display,
                                const Palette& palette,
                                const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    const bool renaming = model.categoryFormMode() == FormMode::RenameCategory;
    drawExternalBase(display, palette, context,
                     renaming ? "RSS READER // RENAME CATEGORY"
                              : "RSS READER // NEW CATEGORY");
    drawExternalPanel(display, palette, 32, 38, 256, 150, "CATEGORY NAME");
    drawExternalInputField(display, palette, 48, 60, 224, "NAME",
                           model.categoryFormName(), model.categoryFormCursor(),
                           true, "E.G. TECHNOLOGY", nullptr);
    if (model.categoryFormError()[0] != '\0') {
        drawTruncated(display, 48, 103, model.categoryFormError(), 224,
                      palette.peak, palette.off);
    } else {
        char limit[48] = {0};
        std::snprintf(limit, sizeof(limit), "%u OF 5 USER CATEGORIES IN USE",
                      static_cast<unsigned>(model.categoryCount()));
        drawTruncated(display, 48, 103, limit, 224, palette.mid, palette.off);
    }
    drawTruncated(display, 48, 132, "CTRL+; TYPES :", 224, palette.dim, palette.off);
    drawTruncated(display, 48, 148, "ENTER SAVE   ESC CANCEL", 224, palette.main, palette.off);
    drawExternalFooter(display, palette, "TYPE NAME ENTER SAVE ESC CANCEL");
}

void drawExternalConfirmButton(LovyanGFX& display,
                               const Palette& palette,
                               int x,
                               int y,
                               int width,
                               const char* label,
                               bool selected) {
    display.fillRect(x, y, width, 20, selected ? palette.main : palette.off);
    display.drawRect(x, y, width, 20, selected ? palette.peak : palette.mid);
    drawTruncated(display, x + 6, y + 6, label, width - 12,
                  selected ? palette.black : palette.main,
                  selected ? palette.main : palette.off);
}

void renderExternalDeleteConfirm(LovyanGFX& display,
                                 const Palette& palette,
                                 const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawExternalBase(display, palette, context,
                     model.confirmKind() == ConfirmKind::Feed
                         ? "RSS READER // DELETE FEED?"
                         : "RSS READER // DELETE CATEGORY?");
    drawExternalPanel(display, palette, 40, 38, 240, 168, "CONFIRM DELETE");
    if (model.confirmKind() == ConfirmKind::Feed) {
        drawCentered(display, 48, 272, 61, "DELETE THIS SUBSCRIPTION?",
                     palette.mid, palette.off);
        drawCentered(display, 48, 272, 83, model.confirmFeedName(),
                     palette.peak, palette.off);
        drawTruncated(display, 56, 105, model.confirmFeedUrl(), 208,
                      palette.main, palette.off);
        drawCentered(display, 48, 272, 126, "THE FEED RECORD WILL BE REMOVED",
                     palette.dim, palette.off);
    } else {
        char line[80] = {0};
        drawCentered(display, 48, 272, 61, "DELETE THIS CATEGORY?",
                     palette.mid, palette.off);
        drawCentered(display, 48, 272, 83, model.confirmCategoryName(),
                     palette.peak, palette.off);
        std::snprintf(line, sizeof(line), "%u FEED(S) WILL MOVE TO UNCATEGORISED",
                      static_cast<unsigned>(model.confirmCategoryFeedCount()));
        drawCentered(display, 48, 272, 108, line, palette.main, palette.off);
        drawCentered(display, 48, 272, 126, "NO FEEDS WILL BE DELETED",
                     palette.dim, palette.off);
    }
    drawExternalConfirmButton(display, palette, 56, 154, 100, "[ CANCEL ]",
                              model.confirmSelection() == 0);
    drawExternalConfirmButton(display, palette, 164, 154, 100, "[ DELETE ]",
                              model.confirmSelection() == 1);
    if (model.statusText()[0] != '\0') {
        drawTruncated(display, 56, 181, model.statusText(), 208,
                      palette.peak, palette.off);
    }
    drawExternalFooter(display, palette, "L/R SELECT ENTER CONFIRM ESC CANCEL");
}

void renderExternalOpmlBrowser(LovyanGFX& display,
                                 const Palette& palette,
                                 const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawExternalBase(display, palette, context, "RSS READER // IMPORT OPML");
    drawExternalPanel(display, palette, 8, 24, 304, 192, "OPML FILE BROWSER");

    char path[96] = {0};
    std::snprintf(path, sizeof(path), "SD:%s", model.opmlDirectory());
    drawTruncated(display, 14, 47, path, 292, palette.peak, palette.off);
    display.drawFastHLine(14, 59, 292, palette.grid);

    const size_t count = model.opmlEntryCount();
    if (count == 0) {
        drawCentered(display, 16, 304, 88, "NO OPML FILES IN THIS DIRECTORY",
                     palette.mid, palette.off);
        drawCentered(display, 16, 304, 108, "ESC GOES TO THE PARENT DIRECTORY",
                     palette.dim, palette.off);
    } else {
        const size_t selected = std::min(model.selectedOpmlEntry(), count - 1);
        const int rows = 8;
        const size_t first = selected >= static_cast<size_t>(rows)
                                 ? selected - rows + 1
                                 : 0;
        for (int row = 0; row < rows; ++row) {
            const size_t index = first + static_cast<size_t>(row);
            if (index >= count) break;
            const RssDirectoryEntry& entry = model.opmlEntries()[index];
            const bool active = index == selected;
            const int y = 65 + row * 16;
            if (active) {
                display.fillRect(12, y - 2, 296, 14, palette.main);
                display.drawRect(12, y - 2, 296, 14, palette.peak);
            }
            char label[80] = {0};
            std::snprintf(label, sizeof(label), "%s %s",
                          entry.isDirectory ? "[DIR]" : "[OPML]", entry.name);
            drawTruncated(display, 17, y, label, 286,
                          active ? palette.black : palette.main,
                          active ? palette.main : palette.off);
        }
    }

    if (model.opmlBrowserTruncated()) {
        drawTruncated(display, 14, 197, "[!] DIRECTORY LIST TRUNCATED",
                      292, palette.peak, palette.off);
    } else if (model.opmlError()[0] != '\0') {
        drawTruncated(display, 14, 197, model.opmlError(), 292,
                      palette.peak, palette.off);
    } else if (model.statusText()[0] != '\0') {
        drawTruncated(display, 14, 197, model.statusText(), 292,
                      model.statusIsError() ? palette.peak : palette.mid,
                      palette.off);
    }
    drawExternalFooter(display, palette, externalFooter(Screen::OpmlBrowser));
}

void renderExternalOpmlPreview(LovyanGFX& display,
                                const Palette& palette,
                                const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawExternalBase(display, palette, context, "IMPORT OPML // PREVIEW");
    drawExternalPanel(display, palette, 8, 24, 150, 192, "SUBSCRIPTIONS");
    drawExternalPanel(display, palette, 166, 24, 146, 192, "IMPORT DETAIL");

    const size_t count = model.opmlData().subscriptionCount;
    if (count > 0) {
        const size_t selected = std::min(model.selectedOpmlPreviewRow(), count - 1);
        const int rows = 8;
        const size_t first = selected >= static_cast<size_t>(rows)
                                 ? selected - rows + 1
                                 : 0;
        for (int row = 0; row < rows; ++row) {
            const size_t index = first + static_cast<size_t>(row);
            if (index >= count) break;
            const bool active = index == selected;
            const int y = 45 + row * 19;
            if (active) {
                display.fillRect(12, y - 2, 142, 17, palette.main);
                display.drawRect(12, y - 2, 142, 17, palette.peak);
            }
            drawTruncated(display, 17, y, model.opmlData().subscriptions[index].title,
                          132, active ? palette.black : palette.main,
                          active ? palette.main : palette.off);
        }

        const OpmlSubscription* subscription = model.selectedOpmlSubscription();
        if (subscription) {
            char line[80] = {0};
            std::snprintf(line, sizeof(line), "FEEDS   %u",
                          static_cast<unsigned>(count));
            drawTruncated(display, 174, 46, line, 130, palette.main, palette.off);
            std::snprintf(line, sizeof(line), "GROUPS  %u",
                          static_cast<unsigned>(model.opmlGroupCount()));
            drawTruncated(display, 174, 60, line, 130, palette.main, palette.off);
            std::snprintf(line, sizeof(line), "DUP     %u",
                          static_cast<unsigned>(model.opmlData().duplicateCount));
            drawTruncated(display, 174, 74, line, 130, palette.mid, palette.off);
            std::snprintf(line, sizeof(line), "INVALID %u",
                          static_cast<unsigned>(model.opmlData().invalidCount));
            drawTruncated(display, 174, 88, line, 130, palette.mid, palette.off);
            std::snprintf(line, sizeof(line), "OVER32  %u",
                          static_cast<unsigned>(model.opmlData().capacitySkippedCount));
            drawTruncated(display, 174, 102, line, 130, palette.mid, palette.off);
            display.drawFastHLine(174, 116, 130, palette.grid);
            drawTruncated(display, 174, 123, subscription->groupName[0]
                                                   ? subscription->groupName
                                                   : "UNCATEGORISED",
                          130, palette.peak, palette.off);
            drawTruncated(display, 174, 137, subscription->url, 130,
                          palette.main, palette.off);
            drawTruncated(display, 174, 151, subscription->title, 130,
                          palette.mid, palette.off);
            drawTruncated(display, 174, 183, "ENTER: MAP CATEGORIES",
                          130, palette.main, palette.off);
        }
    } else {
        drawCentered(display, 14, 156, 82, "NO NEW FEEDS", palette.mid, palette.off);
        drawCentered(display, 176, 306, 82, "ESC RETURNS TO FILE BROWSER",
                     palette.dim, palette.off);
    }
    drawExternalFooter(display, palette, externalFooter(Screen::OpmlPreview));
}

void renderExternalOpmlMapping(LovyanGFX& display,
                                const Palette& palette,
                                const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawExternalBase(display, palette, context, "IMPORT OPML // CATEGORY MAP");
    drawExternalPanel(display, palette, 8, 24, 304, 192, "GROUP DESTINATIONS");

    char summary[64] = {0};
    std::snprintf(summary, sizeof(summary), "%u GROUPS / %u NEW OF 5",
                  static_cast<unsigned>(model.opmlGroupCount()),
                  static_cast<unsigned>(model.opmlPlannedNewCategories()));
    drawTruncated(display, 14, 45, summary, 292, palette.mid, palette.off);
    display.drawFastHLine(14, 56, 292, palette.grid);

    const size_t count = model.opmlGroupCount();
    const size_t selected = std::min(model.selectedOpmlGroup(), count ? count - 1 : 0);
    const int rows = 7;
    const size_t first = selected >= static_cast<size_t>(rows)
                             ? selected - rows + 1
                             : 0;
    for (int row = 0; row < rows; ++row) {
        const size_t index = first + static_cast<size_t>(row);
        if (index >= count) break;
        const bool active = index == selected;
        const int y = 62 + row * 20;
        if (active) {
            display.fillRect(12, y - 2, 296, 18, palette.main);
            display.drawRect(12, y - 2, 296, 18, palette.peak);
        }
        drawTruncated(display, 17, y, model.opmlGroupName(index), 112,
                      active ? palette.black : palette.main,
                      active ? palette.main : palette.off);
        char destination[48] = {0};
        model.opmlGroupDestinationLabel(index, destination, sizeof(destination));
        drawTruncated(display, 143, y, destination, 154,
                      active ? palette.black : palette.mid,
                      active ? palette.main : palette.off);
    }

    const char* status = model.opmlError()[0] ? model.opmlError()
                                              : model.statusText();
    if (status[0] != '\0') {
        drawTruncated(display, 14, 199, status, 292,
                      model.statusIsError() ? palette.peak : palette.mid,
                      palette.off);
    }
    drawExternalFooter(display, palette, externalFooter(Screen::OpmlMapping));
}

void renderExternalOpmlConfirm(LovyanGFX& display,
                                const Palette& palette,
                                const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawExternalBase(display, palette, context, "IMPORT OPML // CONFIRM");
    drawExternalPanel(display, palette, 32, 34, 256, 174, "CONFIRM IMPORT");

    drawTruncated(display, 44, 56, model.opmlSourcePath(), 232,
                  palette.peak, palette.off);
    char line[80] = {0};
    std::snprintf(line, sizeof(line), "IMPORT       %u FEEDS",
                  static_cast<unsigned>(model.opmlData().subscriptionCount));
    drawTruncated(display, 44, 76, line, 232, palette.main, palette.off);
    std::snprintf(line, sizeof(line), "CREATE       %u NEW CATEGORIES",
                  static_cast<unsigned>(model.opmlPlannedNewCategories()));
    drawTruncated(display, 44, 92, line, 232, palette.main, palette.off);
    std::snprintf(line, sizeof(line), "DUPLICATES   %u SKIPPED",
                  static_cast<unsigned>(model.opmlData().duplicateCount));
    drawTruncated(display, 44, 108, line, 232, palette.mid, palette.off);
    std::snprintf(line, sizeof(line), "INVALID      %u REJECTED",
                  static_cast<unsigned>(model.opmlData().invalidCount));
    drawTruncated(display, 44, 124, line, 232, palette.mid, palette.off);
    std::snprintf(line, sizeof(line), "CAPACITY     %u SKIPPED",
                  static_cast<unsigned>(model.opmlData().capacitySkippedCount));
    drawTruncated(display, 44, 140, line, 232, palette.mid, palette.off);
    drawTruncated(display, 44, 154, "EXISTING FEEDS REMAIN UNCHANGED",
                  232, palette.dim, palette.off);

    drawExternalConfirmButton(display, palette, 56, 169, 92, "[ CANCEL ]",
                              model.opmlConfirmSelection() == 0);
    drawExternalConfirmButton(display, palette, 172, 169, 92, "[ IMPORT ]",
                              model.opmlConfirmSelection() == 1);
    if (model.opmlError()[0] != '\0') {
        drawTruncated(display, 44, 194, model.opmlError(), 232,
                      palette.peak, palette.off);
    }
    drawExternalFooter(display, palette, externalFooter(Screen::OpmlConfirm));
}

void renderExternalOpmlResult(LovyanGFX& display,
                               const Palette& palette,
                               const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    const bool failed = model.statusIsError();
    drawExternalBase(display, palette, context,
                     failed ? "RSS READER // IMPORT FAILED"
                            : "RSS READER // IMPORT COMPLETE");
    drawExternalPanel(display, palette, 32, 38, 256, 156,
                      failed ? "OPML ERROR" : "IMPORT SUMMARY");

    if (model.opmlError()[0] != '\0') {
        drawCentered(display, 40, 280, 60, model.opmlError(),
                     palette.peak, palette.off);
    } else {
        drawCentered(display, 40, 280, 60, "OPML IMPORT FINISHED",
                     palette.peak, palette.off);
    }

    char line[80] = {0};
    std::snprintf(line, sizeof(line), "IMPORTED         %u",
                  static_cast<unsigned>(model.opmlImportedCount()));
    drawTruncated(display, 48, 82, line, 224, palette.main, palette.off);
    std::snprintf(line, sizeof(line), "DUPLICATES SKIP  %u",
                  static_cast<unsigned>(model.opmlDuplicateSkipped()));
    drawTruncated(display, 48, 97, line, 224, palette.mid, palette.off);
    std::snprintf(line, sizeof(line), "INVALID REJECTED %u",
                  static_cast<unsigned>(model.opmlInvalidCount()));
    drawTruncated(display, 48, 112, line, 224, palette.mid, palette.off);
    std::snprintf(line, sizeof(line), "CAPACITY SKIP    %u",
                  static_cast<unsigned>(model.opmlCapacitySkipped()));
    drawTruncated(display, 48, 127, line, 224, palette.mid, palette.off);
    std::snprintf(line, sizeof(line), "NEW CATEGORIES   %u",
                  static_cast<unsigned>(model.opmlCreatedCategories()));
    drawTruncated(display, 48, 142, line, 224, palette.main, palette.off);
    drawTruncated(display, 48, 166, model.opmlSourcePath(), 224,
                  palette.dim, palette.off);
    drawTruncated(display, 48, 181,
                  model.opmlResultToBrowser() ? "ENTER OR ESC: FILE BROWSER"
                                              : "ENTER OR ESC: ALL FEEDS",
                  224, palette.main, palette.off);
    drawExternalFooter(display, palette, externalFooter(Screen::OpmlResult));
}

void renderExternal(LovyanGFX& display, const RenderContext& context) {
    if (!context.model) return;
    const Palette& palette = kExternalPalette;
    if (context.model->menuOpen()) {
        renderExternalMenu(display, palette, context);
        return;
    }
    switch (context.model->screen()) {
        case Screen::AllFeeds:
            renderExternalMain(display, palette, context);
            break;
        case Screen::Categories:
            renderExternalCategories(display, palette, context);
            break;
        case Screen::FeedSelection:
            renderExternalFeedSelection(display, palette, context);
            break;
        case Screen::ManageFeeds:
            renderExternalManageFeeds(display, palette, context);
            break;
        case Screen::ArticleReader:
            renderExternalArticleReader(display, palette, context);
            break;
        case Screen::FeedForm:
            renderExternalFeedForm(display, palette, context);
            break;
        case Screen::CategoryForm:
            renderExternalCategoryForm(display, palette, context);
            break;
        case Screen::DeleteConfirm:
            renderExternalDeleteConfirm(display, palette, context);
            break;
        case Screen::OpmlBrowser:
            renderExternalOpmlBrowser(display, palette, context);
            break;
        case Screen::OpmlPreview:
            renderExternalOpmlPreview(display, palette, context);
            break;
        case Screen::OpmlMapping:
            renderExternalOpmlMapping(display, palette, context);
            break;
        case Screen::OpmlConfirm:
            renderExternalOpmlConfirm(display, palette, context);
            break;
        case Screen::OpmlResult:
            renderExternalOpmlResult(display, palette, context);
            break;
    }
}

constexpr float kInternalChromeScale = 2.5f;
constexpr float kInternalContentScale = 3.0f;
constexpr int kInternalContentTop = 27;
constexpr int kInternalContentLine = 24;
constexpr int kInternalFooterY = 117;

void drawInternalFooter(LovyanGFX& display,
                        const Palette& palette,
                        Screen screen,
                        const char* overrideText = nullptr) {
    drawTruncated(display, 4, kInternalFooterY,
                  overrideText ? overrideText : internalFooter(screen),
                  232, palette.main, palette.off, kInternalChromeScale);
}

void drawInternalBodyText(LovyanGFX& display,
                          int x,
                          int y,
                          const char* text,
                          int maxWidth,
                          uint16_t foreground,
                          uint16_t background) {
    drawTruncated(display, x, y, text, maxWidth, foreground, background,
                  kInternalContentScale);
}

void drawInternalBodyCentered(LovyanGFX& display,
                              int y,
                              const char* text,
                              uint16_t foreground,
                              uint16_t background) {
    drawCentered(display, 4, 236, y, text, foreground, background,
                 kInternalContentScale);
}

void drawInternalBase(LovyanGFX& display,
                      const Palette& palette,
                      const RenderContext& context,
                      const char* title) {
    const bool focused = !context.externalReady || !context.externalFocused;
    display.fillScreen(palette.off);
    display.drawRect(0, 0, 240, 135, focused ? palette.peak : palette.mid);
    drawTruncated(display, 4, 2, title, 196, palette.peak, palette.off,
                  kInternalChromeScale);
    const bool external = context.externalFocused && context.externalReady;
    const char* focusText = external
                                ? (context.wifiConnected ? "E+" : "E-")
                                : (context.wifiConnected ? "I+" : "I-");
    drawTruncated(display, 204, 2, focusText, 32, palette.mid, palette.off,
                  kInternalChromeScale);
    display.drawFastHLine(1, 23, 238, palette.mid);
    display.drawFastHLine(1, 115, 238, palette.mid);
}

void drawInternalMenu(LovyanGFX& display,
                      const Palette& palette,
                      const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawInternalBase(display, palette, context, "RSS // MENU");
    constexpr int rows = 3;
    const size_t selected = std::min(model.menuSelection(),
                                     RssReaderModel::kMenuCount - 1);
    const size_t first = selected >= rows ? selected - rows + 1 : 0;
    for (int row = 0; row < rows; ++row) {
        const size_t index = first + static_cast<size_t>(row);
        if (index >= RssReaderModel::kMenuCount) break;
        const bool active = index == selected;
        const int y = kInternalContentTop + row * kInternalContentLine;
        if (active) {
            display.fillRect(3, y - 1, 234, 23, palette.main);
            display.drawRect(3, y - 1, 234, 23, palette.peak);
        }
        char line[32] = {0};
        std::snprintf(line, sizeof(line), "%c %s", selected == index ? '>' : ' ',
                      RssReaderModel::menuItemLabel(index));
        drawInternalBodyText(display, 8, y + 1, line, 224,
                              active ? palette.black : palette.main,
                              active ? palette.main : palette.off);
    }
    drawInternalFooter(display, palette, Screen::AllFeeds,
                        model.menuNotice()[0] ? model.menuNotice()
                                              : "Fn+M CLOSE");
}

void drawInternalMain(LovyanGFX& display,
                      const Palette& palette,
                      const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawInternalBase(display, palette, context, "RSS // ALL");
    const size_t articleTotal = model.visibleArticleCount();
    const size_t feedTotal = model.visibleFeedCount();
    constexpr int rows = 3;
    if (articleTotal > 0) {
        const size_t selected = std::min(model.selectedArticleCursor(), articleTotal - 1);
        const size_t first = selected >= rows ? selected - rows + 1 : 0;
        for (int row = 0; row < rows; ++row) {
            const size_t index = first + static_cast<size_t>(row);
            if (index >= articleTotal) break;
            const ArticleSummary* article = model.visibleArticle(index);
            if (!article) continue;
            const bool active = index == selected;
            const int y = kInternalContentTop + row * kInternalContentLine;
            if (active) {
                display.fillRect(3, y - 1, 234, 23, palette.main);
                display.drawRect(3, y - 1, 234, 23, palette.peak);
            }
            drawInternalBodyText(display, 8, y + 1, article->title, 224,
                                  active ? palette.black : palette.main,
                                  active ? palette.main : palette.off);
        }
    } else if (feedTotal > 0 && model.activeFeedIndex() >= 0) {
        const Feed* feed = model.visibleFeed(0);
        drawInternalBodyCentered(display, 36,
                                 feed ? feed->name : "NO ARTICLES",
                                 palette.mid, palette.off);
        drawInternalBodyCentered(display, 60, "NO ARTICLES", palette.peak, palette.off);
        drawTruncated(display, 4, 88, "PRESS R TO REFRESH", 232,
                      palette.main, palette.off, kInternalChromeScale);
    } else if (feedTotal > 0) {
        const size_t selected = std::min(model.selectedFeedCursor(), feedTotal - 1);
        const size_t first = selected >= rows ? selected - rows + 1 : 0;
        for (int row = 0; row < rows; ++row) {
            const size_t index = first + static_cast<size_t>(row);
            if (index >= feedTotal) break;
            const Feed* feed = model.visibleFeed(index);
            if (!feed) continue;
            const bool active = index == selected;
            const int y = kInternalContentTop + row * kInternalContentLine;
            if (active) {
                display.fillRect(3, y - 1, 234, 23, palette.main);
                display.drawRect(3, y - 1, 234, 23, palette.peak);
            }
            drawInternalBodyText(display, 8, y + 1, feed->name, 224,
                                  active ? palette.black : palette.main,
                                  active ? palette.main : palette.off);
        }
    } else {
        drawInternalBodyCentered(display, 38, "NO SUBSCRIPTIONS",
                                 palette.mid, palette.off);
        drawInternalBodyCentered(display, 60, "PRESS N", palette.dim, palette.off);
    }

    char contextLine[64] = {0};
    if (articleTotal > 0) {
        std::snprintf(contextLine, sizeof(contextLine), "%s %uA",
                      model.filterLabel(), static_cast<unsigned>(articleTotal));
    } else {
        const Feed* selected = model.visibleFeed(model.selectedFeedCursor());
        if (selected) {
            std::snprintf(contextLine, sizeof(contextLine), "%s",
                          feedCategoryLabel(model, *selected));
        } else {
            std::snprintf(contextLine, sizeof(contextLine), "SD:%s",
                          storageStateText(context));
        }
    }
    drawInternalFooter(display, palette, Screen::AllFeeds,
                        model.statusText()[0] ? model.statusText()
                                              : contextLine);
}

void drawInternalCategories(LovyanGFX& display,
                            const Palette& palette,
                            const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawInternalBase(display, palette, context, "RSS // CATS");
    const size_t count = model.categoryRowCount();
    const size_t selected = std::min(model.selectedCategoryRow(), count ? count - 1 : 0);
    constexpr int rows = 3;
    const size_t first = selected >= rows ? selected - rows + 1 : 0;
    for (int row = 0; row < rows; ++row) {
        const size_t index = first + static_cast<size_t>(row);
        if (index >= count) break;
        const bool active = index == selected;
        const int y = kInternalContentTop + row * kInternalContentLine;
        if (active) {
            display.fillRect(3, y - 1, 234, 23, palette.main);
            display.drawRect(3, y - 1, 234, 23, palette.peak);
        }
        drawInternalBodyText(display, 8, y + 1, model.categoryRowLabel(index), 150,
                              active ? palette.black : palette.main,
                              active ? palette.main : palette.off);
        char counts[16] = {0};
        std::snprintf(counts, sizeof(counts), "%uF/%uA",
                      static_cast<unsigned>(model.categoryRowFeedCount(index)),
                      static_cast<unsigned>(model.categoryRowArticleCount(index)));
        drawTruncated(display, 164, y + 3, counts, 68,
                      active ? palette.black : palette.mid,
                      active ? palette.main : palette.off,
                      kInternalChromeScale);
    }
    drawInternalFooter(display, palette, Screen::Categories,
                        model.statusText()[0] ? model.statusText() : nullptr);
}

void drawInternalFeedSelection(LovyanGFX& display,
                               const Palette& palette,
                               const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawInternalBase(display, palette, context, "RSS // FEEDS");
    const size_t count = model.feedCount();
    if (count == 0) {
        drawInternalBodyCentered(display, 40, "NO FEEDS", palette.mid, palette.off);
        drawInternalBodyCentered(display, 62, "PRESS N", palette.dim, palette.off);
    } else {
        const size_t selected = std::min(model.selectedFeedRow(), count - 1);
        constexpr int rows = 3;
        const size_t first = selected >= rows ? selected - rows + 1 : 0;
        for (int row = 0; row < rows; ++row) {
            const size_t index = first + static_cast<size_t>(row);
            if (index >= count) break;
            const Feed& feed = model.feed(index);
            const bool active = index == selected;
            const int y = kInternalContentTop + row * kInternalContentLine;
            if (active) {
                display.fillRect(3, y - 1, 234, 23, palette.main);
                display.drawRect(3, y - 1, 234, 23, palette.peak);
            }
            drawInternalBodyText(display, 8, y + 1, feed.name, 188,
                                  active ? palette.black : palette.main,
                                  active ? palette.main : palette.off);
            char countText[12] = {0};
            std::snprintf(countText, sizeof(countText), "%uA",
                          static_cast<unsigned>(model.feedArticleCount(index)));
            drawTruncated(display, 200, y + 3, countText, 34,
                          active ? palette.black : palette.mid,
                          active ? palette.main : palette.off,
                          kInternalChromeScale);
        }
    }
    const char* footer = model.statusText()[0] ? model.statusText() : nullptr;
    if (!footer && count > 0) {
        const Feed& selectedFeed = model.feed(
            std::min(model.selectedFeedRow(), count - 1));
        footer = feedCategoryLabel(model, selectedFeed);
    }
    drawInternalFooter(display, palette, Screen::FeedSelection, footer);
}

void drawInternalArticleContextDynamic(LovyanGFX& display,
                                       const Palette& palette,
                                       const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    char position[24] = {0};
    formatArticlePosition(model, true, position, sizeof(position));
    char line[48] = {0};
    std::snprintf(line, sizeof(line), "%uX %s W%c",
                  static_cast<unsigned>(model.articleTextScale()), position,
                  context.wifiConnected ? '+' : '-');
    drawInternalFooter(display, palette, Screen::ArticleReader,
                       model.statusText()[0] ? model.statusText() : line);
}

void drawInternalArticleReadingBody(LovyanGFX& display,
                                    const Palette& palette,
                                    const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    const CachedArticle* cached = model.currentArticleContent();
    if (!cached) {
        drawInternalBodyCentered(display, 51,
                                 context.refreshing ? "REFRESHING" : "NO CACHE",
                                 palette.main, palette.off);
        drawTruncated(display, 4, 78,
                      context.wifiConnected ? "USE MENU REFRESH" : "OFFLINE",
                      232, palette.dim, palette.off, kInternalChromeScale);
    } else if (cached->text[0] == '\0') {
        drawInternalBodyCentered(display, 56, "EMPTY ARTICLE",
                                 palette.main, palette.off);
    } else {
        drawArticleBody(display, model, false, model.articleTextScale(),
                        palette.main, palette.off);
    }
}

void drawInternalArticleReadingStatus(LovyanGFX& display,
                                        const Palette& palette,
                                        const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    char footer[32] = {0};
    if (model.statusText()[0] != '\0') {
        drawInternalFooter(display, palette, Screen::ArticleReader,
                           model.statusText());
    } else {
        char position[24] = {0};
        formatArticlePosition(model, false, position, sizeof(position));
        std::snprintf(footer, sizeof(footer), "%s L/R", position);
        drawInternalFooter(display, palette, Screen::ArticleReader, footer);
    }
}

void drawInternalArticleReader(LovyanGFX& display,
                               const Palette& palette,
                               const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    const ArticleSummary* article = model.currentArticle();
    if (context.externalReady) {
        drawInternalBase(display, palette, context, "RSS // READING");
    } else {
        const bool focused = !context.externalReady || !context.externalFocused;
        display.fillScreen(palette.off);
        display.drawRect(0, 0, 240, 135, focused ? palette.peak : palette.mid);
        drawInternalBodyText(display, 6, 2,
                             article ? article->title : "RSS // READER",
                             228, palette.peak, palette.off);
        display.drawFastHLine(1, 26, 238, palette.mid);
        display.drawFastHLine(1, 115, 238, palette.mid);
    }

    if (!article) {
        drawInternalBodyCentered(display, 42, "NO ARTICLE", palette.mid, palette.off);
        drawInternalBodyCentered(display, 69, "ESC BACK", palette.dim, palette.off);
        drawInternalFooter(display, palette, Screen::ArticleReader);
        return;
    }

    const Feed* feed = model.feedForArticle(*article);
    const size_t count = model.visibleArticleCount();
    const size_t selected = std::min(model.selectedArticleCursor(),
                                     count ? count - 1 : 0);
    const uint8_t scale = model.articleTextScale();
    char line[80] = {0};

    if (context.externalReady) {
        std::snprintf(line, sizeof(line), "%s / %s",
                      feed ? feedCategoryLabel(model, *feed) : "UNCATEGORISED",
                      feed ? feed->name : "UNKNOWN FEED");
        drawInternalBodyText(display, 6, 27, line, 228, palette.mid, palette.off);
        drawInternalBodyText(display, 6, 51, article->title, 228,
                             palette.peak, palette.off);
        std::snprintf(line, sizeof(line), "%02u/%02u %s",
                      static_cast<unsigned>(selected + 1),
                      static_cast<unsigned>(count),
                      article->read ? "READ" : "UNREAD");
        drawInternalBodyText(display, 6, 75, line, 228,
                             palette.main, palette.off);
        drawInternalArticleContextDynamic(display, palette, context);
        return;
    }

    // Without an external panel, the compact internal reader uses the same
    // Console-scale text and provides two wrapped article rows per viewport.
    char meta[48] = {0};
    std::snprintf(meta, sizeof(meta), "%02u/%02u %s W%c %uX",
                  static_cast<unsigned>(selected + 1),
                  static_cast<unsigned>(count),
                  article->read ? "READ" : "UNREAD",
                  context.wifiConnected ? '+' : '-',
                  static_cast<unsigned>(scale));
    drawTruncated(display, 6, 27, meta, 228,
                  context.wifiConnected ? palette.main : palette.peak,
                  palette.off, kInternalChromeScale);
    drawInternalArticleReadingBody(display, palette, context);
    drawInternalArticleReadingStatus(display, palette, context);
}

void drawInternalManageFeeds(LovyanGFX& display,
                              const Palette& palette,
                              const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawInternalBase(display, palette, context, "RSS // MANAGE");
    const size_t count = model.feedCount();
    if (count == 0) {
        drawInternalBodyCentered(display, 40, "NO FEEDS", palette.mid, palette.off);
        drawInternalBodyCentered(display, 62, "N NEW", palette.dim, palette.off);
    } else {
        const size_t selected = std::min(model.manageFeedSelection(), count - 1);
        constexpr int rows = 3;
        const size_t first = selected >= rows ? selected - rows + 1 : 0;
        for (int row = 0; row < rows; ++row) {
            const size_t index = first + static_cast<size_t>(row);
            if (index >= count) break;
            const Feed& feed = model.feed(index);
            const bool active = index == selected;
            const int y = kInternalContentTop + row * kInternalContentLine;
            if (active) {
                display.fillRect(3, y - 1, 234, 23, palette.main);
                display.drawRect(3, y - 1, 234, 23, palette.peak);
            }
            drawInternalBodyText(display, 8, y + 1, feed.name, 224,
                                  active ? palette.black : palette.main,
                                  active ? palette.main : palette.off);
        }
    }
    const char* footer = model.statusText()[0] ? model.statusText() : nullptr;
    if (!footer && count > 0) {
        const Feed& selectedFeed = model.feed(
            std::min(model.manageFeedSelection(), count - 1));
        footer = feedCategoryLabel(model, selectedFeed);
    }
    drawInternalFooter(display, palette, Screen::ManageFeeds, footer);
}

void drawInternalFeedForm(LovyanGFX& display,
                           const Palette& palette,
                           const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    const bool editing = model.formMode() == FormMode::EditFeed;
    drawInternalBase(display, palette, context,
                     editing ? "RSS // EDIT" : "RSS // ADD");
    const int fieldIndex = 1 + static_cast<int>(model.formField());
    char fieldLine[24] = {0};
    std::snprintf(fieldLine, sizeof(fieldLine), "FIELD %d / 3", fieldIndex);
    drawTruncated(display, 4, 27, fieldLine, 232, palette.mid, palette.off,
                  kInternalChromeScale);

    const char* label = model.formField() == FormField::Url
                            ? "URL"
                            : (model.formField() == FormField::Name ? "NAME"
                                                                   : "CATEGORY");
    const char* text = nullptr;
    size_t cursor = 0;
    const char* placeholder = nullptr;
    const bool selector = model.formField() == FormField::Category;
    if (model.formField() == FormField::Url) {
        text = model.formUrl();
        cursor = model.formUrlCursor();
        placeholder = "HTTPS://...";
    } else if (model.formField() == FormField::Name) {
        text = model.formName();
        cursor = model.formNameCursor();
        placeholder = "AUTO";
    } else {
        const size_t option = model.formCategoryIndex() == RssCatalog::kUncategorised
                                  ? 0
                                  : static_cast<size_t>(model.formCategoryIndex() + 1);
        text = model.formCategoryOptionLabel(option);
        placeholder = "UNCATEGORISED";
    }

    drawInternalBodyText(display, 6, 50, label, 228, palette.mid, palette.off);
    display.drawRect(4, 76, 232, 30, palette.peak);
    constexpr int kTextX = 10;
    constexpr int kTextY = 80;
    constexpr int kCharWidth = 18;
    constexpr int kMaxChars = 12;
    const size_t length = text ? std::strlen(text) : 0;
    const size_t start = cursor >= static_cast<size_t>(kMaxChars)
                             ? cursor - static_cast<size_t>(kMaxChars) + 1
                             : 0;
    char visible[24] = {0};
    size_t copyLength = length > start ? length - start : 0;
    copyLength = std::min<size_t>(copyLength, sizeof(visible) - 1);
    if (copyLength > 0) {
        std::memcpy(visible, text + start, copyLength);
        visible[copyLength] = '\0';
        drawInternalBodyText(display, kTextX, kTextY, visible, 220,
                             palette.main, palette.off);
    } else if (placeholder) {
        drawInternalBodyText(display, kTextX, kTextY, placeholder, 220,
                             palette.dim, palette.off);
    }
    if (!selector) {
        const size_t column = cursor - start;
        display.fillRect(kTextX + static_cast<int>(column) * kCharWidth,
                         kTextY, 17, 21, palette.peak);
    }

    const bool error = model.formError()[0] != '\0';
    drawInternalFooter(display, palette, Screen::FeedForm,
                       error ? model.formError()
                             : (selector ? "L/R CHANGE ENT SAVE"
                                         : "L/R CUR ENT NEXT"));
}

void drawInternalCategoryForm(LovyanGFX& display,
                              const Palette& palette,
                              const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    const bool renaming = model.categoryFormMode() == FormMode::RenameCategory;
    drawInternalBase(display, palette, context,
                     renaming ? "RSS // NAME" : "RSS // NEW");
    drawInternalBodyText(display, 6, 27, "NAME", 228, palette.mid, palette.off);
    display.drawRect(4, 55, 232, 30, palette.peak);
    constexpr int kTextX = 10;
    constexpr int kTextY = 59;
    constexpr int kCharWidth = 18;
    constexpr int kMaxChars = 12;
    const char* text = model.categoryFormName();
    const size_t cursor = model.categoryFormCursor();
    const size_t length = text ? std::strlen(text) : 0;
    const size_t start = cursor >= static_cast<size_t>(kMaxChars)
                             ? cursor - static_cast<size_t>(kMaxChars) + 1
                             : 0;
    char visible[24] = {0};
    size_t copyLength = length > start ? length - start : 0;
    copyLength = std::min<size_t>(copyLength, sizeof(visible) - 1);
    if (copyLength > 0) {
        std::memcpy(visible, text + start, copyLength);
        visible[copyLength] = '\0';
        drawInternalBodyText(display, kTextX, kTextY, visible, 220,
                             palette.main, palette.off);
    } else {
        drawInternalBodyText(display, kTextX, kTextY, "NAME", 220,
                             palette.dim, palette.off);
    }
    display.fillRect(kTextX + static_cast<int>(cursor - start) * kCharWidth,
                     kTextY, 17, 21, palette.peak);

    const bool error = model.categoryFormError()[0] != '\0';
    char hint[48] = {0};
    if (error) {
        std::snprintf(hint, sizeof(hint), "%s", model.categoryFormError());
    } else {
        std::snprintf(hint, sizeof(hint), "%u/5 USED",
                      static_cast<unsigned>(model.categoryCount()));
    }
    drawInternalFooter(display, palette, Screen::CategoryForm, hint);
}

void drawInternalConfirmButton(LovyanGFX& display,
                               const Palette& palette,
                               int x,
                               int y,
                               int width,
                               const char* label,
                               bool selected) {
    display.fillRect(x, y, width, 26, selected ? palette.main : palette.off);
    display.drawRect(x, y, width, 26, selected ? palette.peak : palette.mid);
    drawTruncated(display, x + 6, y + 4, label, width - 12,
                  selected ? palette.black : palette.main,
                  selected ? palette.main : palette.off,
                  kInternalChromeScale);
}

void drawInternalOpmlBrowser(LovyanGFX& display,
                              const Palette& palette,
                              const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawInternalBase(display, palette, context, "RSS // OPML");
    char path[48] = {0};
    std::snprintf(path, sizeof(path), "SD:%s", model.opmlDirectory());
    drawInternalBodyText(display, 6, 27, path, 228, palette.peak, palette.off);

    const size_t count = model.opmlEntryCount();
    if (count == 0) {
        drawInternalBodyCentered(display, 50, "NO OPML FILES", palette.mid, palette.off);
        drawInternalBodyCentered(display, 73, "ESC BACK", palette.dim, palette.off);
    } else {
        const size_t selected = std::min(model.selectedOpmlEntry(), count - 1);
        constexpr int rows = 2;
        const size_t first = selected >= rows ? selected - rows + 1 : 0;
        for (int row = 0; row < rows; ++row) {
            const size_t index = first + static_cast<size_t>(row);
            if (index >= count) break;
            const RssDirectoryEntry& entry = model.opmlEntries()[index];
            const bool active = index == selected;
            const int y = 51 + row * kInternalContentLine;
            if (active) {
                display.fillRect(3, y - 1, 234, 23, palette.main);
                display.drawRect(3, y - 1, 234, 23, palette.peak);
            }
            char label[72] = {0};
            std::snprintf(label, sizeof(label), "%c %s",
                          entry.isDirectory ? 'D' : 'O', entry.name);
            drawInternalBodyText(display, 8, y + 1, label, 224,
                                  active ? palette.black : palette.main,
                                  active ? palette.main : palette.off);
        }
    }

    const char* status = model.opmlBrowserTruncated()
                             ? "[!] TRUNCATED"
                             : (model.opmlError()[0] ? model.opmlError()
                                                     : model.statusText());
    if (status[0] != '\0') {
        drawTruncated(display, 4, 106, status, 232,
                      model.statusIsError() || model.opmlBrowserTruncated()
                          ? palette.peak : palette.mid,
                      palette.off, kInternalChromeScale);
    }
    drawInternalFooter(display, palette, Screen::OpmlBrowser);
}

void drawInternalOpmlPreview(LovyanGFX& display,
                              const Palette& palette,
                              const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawInternalBase(display, palette, context, "RSS // PREVIEW");
    char line[48] = {0};
    std::snprintf(line, sizeof(line), "F%u G%u D%u I%u C%u",
                  static_cast<unsigned>(model.opmlData().subscriptionCount),
                  static_cast<unsigned>(model.opmlGroupCount()),
                  static_cast<unsigned>(model.opmlData().duplicateCount),
                  static_cast<unsigned>(model.opmlData().invalidCount),
                  static_cast<unsigned>(model.opmlData().capacitySkippedCount));
    drawTruncated(display, 4, 27, line, 232, palette.mid, palette.off,
                  kInternalChromeScale);

    const OpmlSubscription* subscription = model.selectedOpmlSubscription();
    if (subscription) {
        drawInternalBodyText(display, 6, 50, subscription->title, 228,
                             palette.peak, palette.off);
        drawInternalBodyText(display, 6, 75,
                             subscription->groupName[0] ? subscription->groupName
                                                        : "UNCATEGORISED",
                             228, palette.main, palette.off);
        std::snprintf(line, sizeof(line), "%u/%u",
                      static_cast<unsigned>(model.selectedOpmlPreviewRow() + 1),
                      static_cast<unsigned>(model.opmlData().subscriptionCount));
        drawInternalFooter(display, palette, Screen::OpmlPreview,
                           model.statusText()[0] ? model.statusText() : line);
        return;
    } else {
        drawInternalBodyCentered(display, 58, "NO NEW FEEDS", palette.mid, palette.off);
    }
    drawInternalFooter(display, palette, Screen::OpmlPreview,
                        model.statusText()[0] ? model.statusText() : nullptr);
}

void drawInternalOpmlMapping(LovyanGFX& display,
                              const Palette& palette,
                              const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawInternalBase(display, palette, context, "RSS // MAP");
    char line[48] = {0};
    std::snprintf(line, sizeof(line), "NEW %u/5  GROUP %u/%u",
                  static_cast<unsigned>(model.opmlPlannedNewCategories()),
                  static_cast<unsigned>(model.selectedOpmlGroup() + 1),
                  static_cast<unsigned>(model.opmlGroupCount()));
    drawTruncated(display, 4, 27, line, 232, palette.mid, palette.off,
                  kInternalChromeScale);
    drawInternalBodyText(display, 6, 50, model.opmlGroupName(model.selectedOpmlGroup()),
                         228, palette.peak, palette.off);
    char destination[40] = {0};
    model.opmlGroupDestinationLabel(model.selectedOpmlGroup(), destination,
                                    sizeof(destination));
    drawInternalFooter(display, palette, Screen::OpmlMapping,
                       model.opmlError()[0] ? model.opmlError() : destination);
}

void drawInternalOpmlConfirm(LovyanGFX& display,
                              const Palette& palette,
                              const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawInternalBase(display, palette, context, "RSS // CONFIRM");
    drawTruncated(display, 4, 27, model.opmlSourcePath(), 232,
                  palette.peak, palette.off, kInternalChromeScale);
    char line[64] = {0};
    std::snprintf(line, sizeof(line), "IMPORT %u NEW %u",
                  static_cast<unsigned>(model.opmlData().subscriptionCount),
                  static_cast<unsigned>(model.opmlPlannedNewCategories()));
    drawTruncated(display, 4, 50, line, 232, palette.main, palette.off,
                  kInternalChromeScale);
    std::snprintf(line, sizeof(line), "DUP %u BAD %u CAP %u",
                  static_cast<unsigned>(model.opmlData().duplicateCount),
                  static_cast<unsigned>(model.opmlData().invalidCount),
                  static_cast<unsigned>(model.opmlData().capacitySkippedCount));
    drawTruncated(display, 4, 70, line, 232, palette.mid, palette.off,
                  kInternalChromeScale);
    drawInternalConfirmButton(display, palette, 12, 90, 96, "CANCEL",
                               model.opmlConfirmSelection() == 0);
    drawInternalConfirmButton(display, palette, 132, 90, 96, "IMPORT",
                               model.opmlConfirmSelection() == 1);
    drawInternalFooter(display, palette, Screen::OpmlConfirm,
                       model.opmlError()[0] ? model.opmlError()
                                            : "L/R ENT ESC");
}

void drawInternalOpmlResult(LovyanGFX& display,
                             const Palette& palette,
                             const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    const bool failed = model.statusIsError();
    drawInternalBase(display, palette, context,
                     failed ? "RSS // FAILED" : "RSS // IMPORT");
    const char* message = model.opmlError()[0]
                              ? model.opmlError()
                              : (failed ? "IMPORT FAILED" : "IMPORT DONE");
    drawTruncated(display, 4, 27, message, 232, palette.peak, palette.off,
                  kInternalChromeScale);
    char line[48] = {0};
    std::snprintf(line, sizeof(line), "IMPORTED %u",
                  static_cast<unsigned>(model.opmlImportedCount()));
    drawTruncated(display, 4, 50, line, 232, palette.main, palette.off,
                  kInternalChromeScale);
    std::snprintf(line, sizeof(line), "DUP %u BAD %u",
                  static_cast<unsigned>(model.opmlDuplicateSkipped()),
                  static_cast<unsigned>(model.opmlInvalidCount()));
    drawTruncated(display, 4, 70, line, 232, palette.mid, palette.off,
                  kInternalChromeScale);
    drawInternalFooter(display, palette, Screen::OpmlResult,
                       model.opmlResultToBrowser() ? "ENT/ESC FILE BROWSER"
                                                   : "ENT/ESC ALL FEEDS");
}

void drawInternalDeleteConfirm(LovyanGFX& display,
                               const Palette& palette,
                               const RenderContext& context) {
    const RssReaderModel& model = *context.model;
    drawInternalBase(display, palette, context,
                     model.confirmKind() == ConfirmKind::Feed
                         ? "RSS // DELETE"
                         : "RSS // DEL CAT");
    if (model.confirmKind() == ConfirmKind::Feed) {
        drawInternalBodyCentered(display, 27, "DELETE FEED?",
                                 palette.mid, palette.off);
        drawInternalBodyText(display, 6, 51, model.confirmFeedName(), 228,
                             palette.peak, palette.off);
        drawInternalFooter(display, palette, Screen::DeleteConfirm,
                           model.confirmFeedUrl());
    } else {
        drawInternalBodyCentered(display, 27, "DELETE CAT?",
                                 palette.mid, palette.off);
        drawInternalBodyText(display, 6, 51, model.confirmCategoryName(), 228,
                             palette.peak, palette.off);
        char line[48] = {0};
        std::snprintf(line, sizeof(line), "%u->UNCAT",
                      static_cast<unsigned>(model.confirmCategoryFeedCount()));
        drawInternalFooter(display, palette, Screen::DeleteConfirm, line);
    }
    drawInternalConfirmButton(display, palette, 12, 88, 96, "CANCEL",
                               model.confirmSelection() == 0);
    drawInternalConfirmButton(display, palette, 132, 88, 96, "DELETE",
                               model.confirmSelection() == 1);
}

void renderInternalScreen(LovyanGFX& display, const RenderContext& context) {
    if (!context.model) return;
    const Palette& palette = kInternalPalette;
    if (context.model->menuOpen()) {
        drawInternalMenu(display, palette, context);
        return;
    }
    switch (context.model->screen()) {
        case Screen::AllFeeds:
            drawInternalMain(display, palette, context);
            break;
        case Screen::Categories:
            drawInternalCategories(display, palette, context);
            break;
        case Screen::FeedSelection:
            drawInternalFeedSelection(display, palette, context);
            break;
        case Screen::ManageFeeds:
            drawInternalManageFeeds(display, palette, context);
            break;
        case Screen::ArticleReader:
            drawInternalArticleReader(display, palette, context);
            break;
        case Screen::FeedForm:
            drawInternalFeedForm(display, palette, context);
            break;
        case Screen::CategoryForm:
            drawInternalCategoryForm(display, palette, context);
            break;
        case Screen::DeleteConfirm:
            drawInternalDeleteConfirm(display, palette, context);
            break;
        case Screen::OpmlBrowser:
            drawInternalOpmlBrowser(display, palette, context);
            break;
        case Screen::OpmlPreview:
            drawInternalOpmlPreview(display, palette, context);
            break;
        case Screen::OpmlMapping:
            drawInternalOpmlMapping(display, palette, context);
            break;
        case Screen::OpmlConfirm:
            drawInternalOpmlConfirm(display, palette, context);
            break;
        case Screen::OpmlResult:
            drawInternalOpmlResult(display, palette, context);
            break;
    }
}

}  // namespace

void renderInternal(LovyanGFX& display, const RenderContext& context) {
    renderInternalScreen(display, context);
}

void renderInternalArticleViewport(LovyanGFX& display,
                                   const RenderContext& context) {
    if (!context.model || context.model->screen() != Screen::ArticleReader ||
        context.model->menuOpen() || !context.model->currentArticle()) {
        return;
    }

    const Palette& palette = kInternalPalette;
    if (context.externalReady) {
        display.fillRect(4, 114, 232, 21, palette.off);
        drawInternalArticleContextDynamic(display, palette, context);
        return;
    }

    display.fillRect(4, 46, 232, 68, palette.off);
    display.fillRect(4, 114, 232, 21, palette.off);
    drawInternalArticleReadingBody(display, palette, context);
    drawInternalArticleReadingStatus(display, palette, context);
}

void renderExternalCallback(LovyanGFX& display, void* rawContext) {
    const RenderContext* context = static_cast<const RenderContext*>(rawContext);
    if (!context) return;
    renderExternal(display, *context);
}

void renderExternalArticleViewportCallback(LovyanGFX& display, void* rawContext) {
    const RenderContext* context = static_cast<const RenderContext*>(rawContext);
    if (!context || !context->model ||
        context->model->screen() != Screen::ArticleReader ||
        context->model->menuOpen()) {
        return;
    }
    const ArticleSummary* article = context->model->currentArticle();
    if (!article) return;

    const Palette& palette = kExternalPalette;
    display.fillRect(20, 87, 280, 108, palette.off);
    display.fillRect(20, 198, 280, 10, palette.off);
    drawExternalArticleViewportContent(display, palette, *context, *article);
}

}  // namespace rss_reader
}  // namespace cardputer_os
