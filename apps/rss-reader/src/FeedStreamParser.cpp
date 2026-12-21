#include "FeedStreamParser.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace cardputer_os {
namespace rss_reader {
namespace {

const char* localName(const char* name) {
    const char* colon = std::strchr(name, ':');
    return colon ? colon + 1 : name;
}

bool named(const char* name, const char* expected) {
    return std::strcmp(localName(name), expected) == 0;
}

bool nameCharacter(char value) {
    const unsigned char c = static_cast<unsigned char>(value);
    return std::isalnum(c) || c == '_' || c == ':' || c == '-' || c == '.';
}

// Tag attributes are small and bounded by kMaxTag, including quoted '>'s.
bool attribute(const char* tag, const char* wanted, char* out, size_t capacity) {
    const char* cursor = tag + 1;
    while (nameCharacter(*cursor)) ++cursor;
    while (*cursor && *cursor != '>' && *cursor != '/') {
        while (std::isspace(static_cast<unsigned char>(*cursor))) ++cursor;
        const char* start = cursor;
        while (nameCharacter(*cursor)) ++cursor;
        const size_t length = static_cast<size_t>(cursor - start);
        if (length == 0) break;
        while (std::isspace(static_cast<unsigned char>(*cursor))) ++cursor;
        if (*cursor++ != '=') return false;
        while (std::isspace(static_cast<unsigned char>(*cursor))) ++cursor;
        const char quote = *cursor++;
        if (quote != '\'' && quote != '"') return false;
        const char* value = cursor;
        while (*cursor && *cursor != quote) ++cursor;
        if (!*cursor) return false;
        if (std::strlen(wanted) == length && std::memcmp(start, wanted, length) == 0) {
            return decodeFeedText(value, static_cast<size_t>(cursor - value), out, capacity);
        }
        ++cursor;
    }
    return false;
}

}  // namespace

FeedStreamParser::FeedStreamParser(uint32_t feedId, ParsedFeed& output)
    : output_(output), feedId_(feedId) {
    std::memset(&output_, 0, sizeof(output_));
}

bool FeedStreamParser::fail(FeedParseError error) {
    error_ = error;
    return false;
}

void FeedStreamParser::appendField(char value) {
    if (field_ != Field::None && fieldLength_ < kMaxField) {
        fieldText_[fieldLength_++] = value;
        fieldText_[fieldLength_] = '\0';
    }
}

void FeedStreamParser::appendField(const char* bytes, size_t length) {
    for (size_t i = 0; i < length; ++i) appendField(bytes[i]);
}

bool FeedStreamParser::consume(const char* bytes, size_t length) {
    if (error_ != FeedParseError::None) return false;
    if ((!bytes && length) || length > kRssMaxDownloadBytes - received_) {
        return fail(FeedParseError::TooLarge);
    }
    for (size_t i = 0; i < length; ++i) {
        ++received_;
        if (!consumeByte(bytes[i])) return false;
    }
    return true;
}

bool FeedStreamParser::consumeByte(char value) {
    if (value == '\0') return fail(FeedParseError::Malformed);
    if (state_ == State::Comment) {
        if (value == '>' && delimiterCount_ == 2) {
            state_ = State::Text;
            delimiterCount_ = 0;
        } else {
            delimiterCount_ = value == '-' ? std::min(2, delimiterCount_ + 1) : 0;
        }
        return true;
    }
    if (state_ == State::Cdata) {
        if (value == ']') {
            if (delimiterCount_ == 2) appendField(']');
            else ++delimiterCount_;
        } else if (value == '>' && delimiterCount_ == 2) {
            state_ = State::Text;
            delimiterCount_ = 0;
        } else {
            while (delimiterCount_ > 0) {
                appendField(']');
                --delimiterCount_;
            }
            appendField(value);
        }
        return true;
    }
    if (state_ == State::Text) {
        if (value == '<') {
            state_ = State::Tag;
            tag_[0] = '<';
            tagLength_ = 1;
            quote_ = 0;
        } else if (depth_ == 0) {
            // Permit an initial UTF-8 BOM, but no non-whitespace trailing text.
            const unsigned char bom[] = {0xEF, 0xBB, 0xBF};
            if (!std::isspace(static_cast<unsigned char>(value)) &&
                !(received_ <= 3 && !rootClosed_ &&
                  static_cast<unsigned char>(value) == bom[received_ - 1])) {
                return fail(FeedParseError::Malformed);
            }
        } else {
            appendField(value);
        }
        return true;
    }

    if (tagLength_ >= kMaxTag) return fail(FeedParseError::TooLarge);
    tag_[tagLength_++] = value;
    tag_[tagLength_] = '\0';
    if (tagLength_ == 4 && std::memcmp(tag_, "<!--", 4) == 0) {
        state_ = State::Comment;
        delimiterCount_ = 0;
    } else if (tagLength_ == 9 && std::memcmp(tag_, "<![CDATA[", 9) == 0) {
        if (depth_ == 0) return fail(FeedParseError::Malformed);
        state_ = State::Cdata;
        delimiterCount_ = 0;
    } else if (quote_) {
        if (value == quote_) quote_ = 0;
    } else if (value == '\'' || value == '"') {
        quote_ = value;
    } else if (value == '>') {
        state_ = State::Text;
        return tagCompleted();
    }
    return true;
}

bool FeedStreamParser::tagCompleted() {
    if (tag_[1] == '?') return true;
    // No external entities, internal DTD or document-sized declaration buffers.
    if (tag_[1] == '!') return fail(FeedParseError::Unsupported);
    const bool closing = tag_[1] == '/';
    const size_t start = closing ? 2 : 1;
    size_t end = start;
    while (nameCharacter(tag_[end])) ++end;
    if (end == start || end - start > kMaxName) return fail(FeedParseError::Malformed);
    char name[kMaxName + 1] = {};
    std::memcpy(name, tag_ + start, end - start);
    if (closing) {
        while (std::isspace(static_cast<unsigned char>(tag_[end]))) ++end;
        if (tag_[end] != '>') return fail(FeedParseError::Malformed);
        return closeElement(name);
    }
    const bool selfClosing = tagLength_ >= 2 && tag_[tagLength_ - 2] == '/';
    if (rootClosed_ || depth_ >= kMaxDepth) return fail(FeedParseError::Malformed);
    if (depth_ == 0) {
        if (named(name, "rss")) output_.format = FeedFormat::Rss20;
        else if (named(name, "feed")) output_.format = FeedFormat::Atom10;
        else return fail(FeedParseError::Unsupported);
        if (output_.format == FeedFormat::Atom10) containerDepth_ = 1;
    }

    if (field_ != Field::None) appendField(tag_, tagLength_);
    std::strcpy(names_[depth_++], name);
    if (output_.format == FeedFormat::Rss20 && depth_ == 2 && named(name, "channel")) {
        if (channelSeen_) return fail(FeedParseError::Malformed);
        channelSeen_ = true;
        containerDepth_ = depth_;
    } else if (containerDepth_ && depth_ == containerDepth_ + 1 &&
               named(name, output_.format == FeedFormat::Rss20 ? "item" : "entry")) {
        articleDepth_ = depth_;
        std::memset(&article_, 0, sizeof(article_));
        contentPriority_ = 0;
        datePriority_ = 0;
    } else if (field_ == Field::None && output_.articleCount < kRssArticlesPerFeed) {
        selectField(name);
    }
    return !selfClosing || closeElement(name, true);
}

void FeedStreamParser::selectField(const char* name) {
    const bool rss = output_.format == FeedFormat::Rss20;
    fieldPriority_ = 1;
    if (articleDepth_ && depth_ == articleDepth_ + 1) {
        if (named(name, "title")) field_ = Field::Title;
        else if (named(name, rss ? "guid" : "id")) field_ = Field::Guid;
        else if (named(name, "link")) {
            if (rss) {
                if (std::strchr(name, ':') == nullptr) field_ = Field::Link;
            } else if (article_.link[0] == '\0') {
                char rel[24] = {};
                attribute(tag_, "rel", rel, sizeof(rel));
                if (rel[0] == '\0' || std::strcmp(rel, "alternate") == 0) {
                    attribute(tag_, "href", article_.link, sizeof(article_.link));
                }
            }
        } else if (named(name, rss ? "pubDate" : "published")) {
            field_ = Field::Date;
            fieldPriority_ = 2;
        } else if (named(name, rss ? "date" : "updated")) {
            field_ = Field::Date;
        } else if (named(name, rss ? "encoded" : "content")) {
            field_ = Field::Content;
            fieldPriority_ = 2;
        } else if (named(name, rss ? "description" : "summary")) {
            field_ = Field::Content;
        }
    } else if (!articleDepth_ && containerDepth_ && depth_ == containerDepth_ + 1) {
        if (named(name, "title")) field_ = Field::FeedTitle;
        else if (named(name, rss ? "description" : "subtitle")) field_ = Field::FeedDescription;
    }
    if (field_ != Field::None) {
        fieldDepth_ = depth_;
        fieldLength_ = 0;
        fieldText_[0] = '\0';
    }
}

void FeedStreamParser::finishField() {
    char* target = nullptr;
    size_t capacity = 0;
    bool markup = false;
    switch (field_) {
        case Field::FeedTitle: target = output_.title; capacity = sizeof(output_.title); break;
        case Field::FeedDescription:
            target = output_.description; capacity = sizeof(output_.description);
            markup = output_.format == FeedFormat::Rss20; break;
        case Field::Title: target = article_.title; capacity = sizeof(article_.title); markup = true; break;
        case Field::Link: target = article_.link; capacity = sizeof(article_.link); break;
        case Field::Guid: target = article_.guid; capacity = sizeof(article_.guid); break;
        case Field::Date:
            if (fieldPriority_ >= datePriority_) {
                target = article_.published; capacity = sizeof(article_.published);
            }
            break;
        case Field::Content:
            if (fieldPriority_ >= contentPriority_) {
                target = article_.text; capacity = sizeof(article_.text); markup = true;
            }
            break;
        case Field::None: break;
    }
    // An empty preferred field must not erase a useful fallback.
    if (target && fieldLength_) {
        char decoded[kRssMaxArticleText + 1] = {};
        const bool ok = markup ? htmlToPlainText(fieldText_, fieldLength_, decoded, capacity)
                               : decodeFeedText(fieldText_, fieldLength_, decoded, capacity);
        if (ok) {
            std::strcpy(target, decoded);
            if (field_ == Field::Date) datePriority_ = fieldPriority_;
            if (field_ == Field::Content) contentPriority_ = fieldPriority_;
        }
    }
    field_ = Field::None;
    fieldDepth_ = 0;
}

void FeedStreamParser::finishArticle() {
    if (output_.articleCount < kRssArticlesPerFeed &&
        (article_.title[0] || article_.guid[0] || article_.link[0])) {
        if (!article_.title[0]) std::strcpy(article_.title, "UNTITLED");
        article_.id = stableArticleId(feedId_, article_.guid, article_.link,
                                     article_.title, article_.published);
        bool duplicate = false;
        for (size_t i = 0; i < output_.articleCount; ++i) {
            if (output_.articles[i].id == article_.id) duplicate = true;
        }
        if (!duplicate) output_.articles[output_.articleCount++] = article_;
    }
    articleDepth_ = 0;
}

bool FeedStreamParser::closeElement(const char* name, bool selfClosing) {
    if (!depth_ || std::strcmp(names_[depth_ - 1], name) != 0) {
        return fail(FeedParseError::Malformed);
    }
    if (field_ != Field::None) {
        if (depth_ == fieldDepth_) finishField();
        else if (!selfClosing) appendField(tag_, tagLength_);
    }
    if (articleDepth_ && depth_ == articleDepth_) finishArticle();
    if (depth_ == containerDepth_) containerDepth_ = 0;
    if (--depth_ == 0) rootClosed_ = true;
    return true;
}

bool FeedStreamParser::finish() {
    if (error_ != FeedParseError::None) return false;
    if (!received_) return fail(FeedParseError::Empty);
    if (!rootClosed_ || depth_ || state_ != State::Text ||
        (output_.format == FeedFormat::Rss20 && !channelSeen_)) {
        return fail(FeedParseError::Malformed);
    }
    return true;
}

}  // namespace rss_reader
}  // namespace cardputer_os
