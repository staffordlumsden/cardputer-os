#pragma once

#include "FeedParser.h"

namespace cardputer_os {
namespace rss_reader {

// The wire limit is independent of the small, fixed amount of retained text.
constexpr size_t kRssMaxDownloadBytes = 1024 * 1024;

// Incremental RSS/Atom parser. No DOM or response-sized allocation. Field text
// is capped, but the rest of each field/document is consumed and validated.
// An unsuccessful finish must never be committed to the offline cache.
class FeedStreamParser {
public:
    FeedStreamParser(uint32_t feedId, ParsedFeed& output);
    bool consume(const char* bytes, size_t length);
    bool finish();
    FeedParseError error() const { return error_; }
    size_t receivedBytes() const { return received_; }

private:
    enum class State : uint8_t { Text, Tag, Comment, Cdata };
    enum class Field : uint8_t {
        None, FeedTitle, FeedDescription, Title, Link, Guid, Date, Content,
    };
    static constexpr size_t kMaxDepth = 24;
    static constexpr size_t kMaxName = 63;
    static constexpr size_t kMaxTag = 2048;
    static constexpr size_t kMaxField = 4096;

    bool consumeByte(char value);
    bool tagCompleted();
    bool closeElement(const char* name, bool selfClosing = false);
    void selectField(const char* name);
    void finishField();
    void finishArticle();
    void appendField(char value);
    void appendField(const char* bytes, size_t length);
    bool fail(FeedParseError error);

    ParsedFeed& output_;
    uint32_t feedId_;
    ParsedArticle article_;
    FeedParseError error_ = FeedParseError::None;
    State state_ = State::Text;
    Field field_ = Field::None;
    char names_[kMaxDepth][kMaxName + 1] = {};
    char tag_[kMaxTag + 1] = {};
    char fieldText_[kMaxField + 1] = {};
    size_t received_ = 0;
    size_t depth_ = 0;
    size_t containerDepth_ = 0;
    size_t articleDepth_ = 0;
    size_t fieldDepth_ = 0;
    size_t tagLength_ = 0;
    size_t fieldLength_ = 0;
    uint8_t delimiterCount_ = 0;
    uint8_t fieldPriority_ = 0;
    uint8_t datePriority_ = 0;
    uint8_t contentPriority_ = 0;
    char quote_ = 0;
    bool rootClosed_ = false;
    bool channelSeen_ = false;
};

}  // namespace rss_reader
}  // namespace cardputer_os
