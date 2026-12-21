#pragma once

#include "FeedStreamParser.h"

namespace cardputer_os {
namespace rss_reader {

enum class FeedResponseError : uint8_t { None, TooLarge, Incomplete, Encoding, Parse };

// Decodes HTTP message framing before XML parsing. Both Content-Length and
// connection-close bodies are supported; chunk headers/trailers never enter
// the XML parser. Every counter, chunk header and trailer has an explicit cap.
class FeedResponseDecoder {
public:
    FeedResponseDecoder(FeedStreamParser& parser, int declaredLength, bool chunked);
    bool consume(const char* bytes, size_t length);
    bool finish();
    bool complete() const { return complete_; }
    FeedResponseError error() const { return error_; }
    size_t payloadBytes() const { return payload_; }

private:
    enum class State : uint8_t { Size, SizeLf, Data, DataCr, DataLf, Trailer, TrailerLf };
    bool fail(FeedResponseError error);
    bool consumePayload(const char* bytes, size_t length);

    FeedStreamParser& parser_;
    int declaredLength_;
    bool chunked_;
    bool complete_ = false;
    FeedResponseError error_ = FeedResponseError::None;
    State state_ = State::Size;
    size_t payload_ = 0;
    size_t wireBytes_ = 0;
    size_t chunkRemaining_ = 0;
    size_t lineLength_ = 0;
    size_t trailerBytes_ = 0;
    bool sizeDigit_ = false;
    bool extension_ = false;
};

}  // namespace rss_reader
}  // namespace cardputer_os
