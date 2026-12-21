#include "FeedResponseDecoder.h"

#include <algorithm>

namespace cardputer_os {
namespace rss_reader {

FeedResponseDecoder::FeedResponseDecoder(FeedStreamParser& parser,
                                         int declaredLength, bool chunked)
    : parser_(parser), declaredLength_(declaredLength), chunked_(chunked) {
    if (!chunked && declaredLength > static_cast<int>(kRssMaxDownloadBytes)) {
        error_ = FeedResponseError::TooLarge;
    }
    complete_ = !chunked && declaredLength == 0;
}

bool FeedResponseDecoder::fail(FeedResponseError error) {
    error_ = error;
    return false;
}

bool FeedResponseDecoder::consumePayload(const char* bytes, size_t length) {
    if (length > kRssMaxDownloadBytes - payload_) return fail(FeedResponseError::TooLarge);
    payload_ += length;
    if (!parser_.consume(bytes, length)) {
        return fail(parser_.error() == FeedParseError::TooLarge
                        ? FeedResponseError::TooLarge : FeedResponseError::Parse);
    }
    return true;
}

bool FeedResponseDecoder::consume(const char* bytes, size_t length) {
    if (error_ != FeedResponseError::None) return false;
    if ((!bytes && length) || length > 2 * kRssMaxDownloadBytes - wireBytes_) {
        return fail(FeedResponseError::TooLarge);
    }
    wireBytes_ += length;
    if (!chunked_) {
        if (declaredLength_ >= 0 && length > static_cast<size_t>(declaredLength_) - payload_) {
            return fail(FeedResponseError::Encoding);
        }
        if (!consumePayload(bytes, length)) return false;
        complete_ = declaredLength_ >= 0 && payload_ == static_cast<size_t>(declaredLength_);
        return true;
    }
    size_t cursor = 0;
    while (cursor < length) {
        if (complete_) return fail(FeedResponseError::Encoding);
        if (state_ == State::Data) {
            const size_t count = std::min(length - cursor, chunkRemaining_);
            if (!consumePayload(bytes + cursor, count)) return false;
            cursor += count;
            chunkRemaining_ -= count;
            if (!chunkRemaining_) state_ = State::DataCr;
            continue;
        }
        const char value = bytes[cursor++];
        switch (state_) {
            case State::Size:
                if (value == '\r') {
                    if (!sizeDigit_) return fail(FeedResponseError::Encoding);
                    state_ = State::SizeLf;
                } else {
                    if (++lineLength_ > 256) return fail(FeedResponseError::TooLarge);
                    if (value == ';' && sizeDigit_) extension_ = true;
                    else if (!extension_) {
                        int digit = -1;
                        if (value >= '0' && value <= '9') digit = value - '0';
                        if (value >= 'a' && value <= 'f') digit = value - 'a' + 10;
                        if (value >= 'A' && value <= 'F') digit = value - 'A' + 10;
                        if (digit < 0) return fail(FeedResponseError::Encoding);
                        if (chunkRemaining_ > (kRssMaxDownloadBytes - digit) / 16) {
                            return fail(FeedResponseError::TooLarge);
                        }
                        chunkRemaining_ = chunkRemaining_ * 16 + digit;
                        sizeDigit_ = true;
                    }
                }
                break;
            case State::SizeLf:
                if (value != '\n') return fail(FeedResponseError::Encoding);
                if (chunkRemaining_ > kRssMaxDownloadBytes - payload_) {
                    return fail(FeedResponseError::TooLarge);
                }
                state_ = chunkRemaining_ ? State::Data : State::Trailer;
                lineLength_ = 0;
                break;
            case State::DataCr:
                if (value != '\r') return fail(FeedResponseError::Encoding);
                state_ = State::DataLf;
                break;
            case State::DataLf:
                if (value != '\n') return fail(FeedResponseError::Encoding);
                state_ = State::Size;
                lineLength_ = 0;
                extension_ = false;
                sizeDigit_ = false;
                break;
            case State::Trailer:
                if (++trailerBytes_ > 4096) return fail(FeedResponseError::TooLarge);
                if (value == '\r') state_ = State::TrailerLf;
                else if (++lineLength_ > 256) return fail(FeedResponseError::TooLarge);
                break;
            case State::TrailerLf:
                if (value != '\n') return fail(FeedResponseError::Encoding);
                complete_ = lineLength_ == 0;
                lineLength_ = 0;
                state_ = State::Trailer;
                break;
            case State::Data: break;
        }
    }
    return true;
}

bool FeedResponseDecoder::finish() {
    if (error_ != FeedResponseError::None) return false;
    if ((chunked_ || declaredLength_ >= 0) && !complete_) {
        return fail(FeedResponseError::Incomplete);
    }
    if (!parser_.finish()) return fail(FeedResponseError::Parse);
    return true;
}

}  // namespace rss_reader
}  // namespace cardputer_os
