#pragma once

#include <bytespool/FramerPolicy.hpp>
#include <bytespool/Types.hpp>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ouch {

struct SplitterLimits {
    std::size_t myMaxBufferedBytes;   // Total incomplete bytes across all streams.
    std::size_t myMaxPendingStreams;  // Streams currently holding incomplete data.
};

inline constexpr SplitterLimits DefaultSplitterLimits{1U << 20U, 64};

enum class SplitterError {
    FrameTooLarge,
    FrameTooShort,
    InvalidFramerResult,
    BufferLimitExceeded,
    TooManyStreams
};

struct PendingStream {
    std::uint16_t myStreamId;
    std::size_t myPendingBytes;

    friend constexpr bool operator==(const PendingStream&, const PendingStream&) = default;
};

template <typename TCallback>
concept MessageCallback = std::invocable<TCallback&, bytespool::Bytes>;

template <typename TCallback>
concept SplitterErrorCallback = std::invocable<TCallback&, SplitterError>;

// Reassembles message fragments independently for each stream. Complete
// messages already contiguous in the supplied payload are delivered zero-copy.
// A message that spans feeds is copied into bounded carry-over storage. The
// byte limit counts retained message bytes; stream bookkeeping is bounded by
// maxPendingStreams.
template <bytespool::FramerPolicy TFramer>
class MessageSplitter {
    static_assert(TFramer::MaxFrameSize > 0,
                  "a message framer must allow at least one byte");

public:
    explicit MessageSplitter(SplitterLimits aLimits, TFramer aFramer = TFramer{})
        : myFramer(std::move(aFramer)), myLimits(aLimits) {}

    // Message bytes include the length prefix. The view is valid only for the
    // duration of the callback. Error callbacks discard the affected stream's
    // carry-over; callback exceptions propagate to the caller.
    template <MessageCallback TOnMessage, SplitterErrorCallback TOnError>
    void feed(std::uint16_t aStreamId, bytespool::Bytes aPayload,
              TOnMessage&& aOnMessage, TOnError&& aOnError) {
        auto pending = myPending.find(aStreamId);
        if (pending == myPending.end()) {
            feedUnbuffered(aStreamId, aPayload, aOnMessage, aOnError);
            return;
        }

        // If a callback throws while a partial message is being assembled,
        // discard it so a later feed cannot deliver the same message twice.
        try {
            feedWithPending(aStreamId, pending, aPayload, aOnMessage, aOnError);
        } catch (...) {
            resetStream(aStreamId);
            throw;
        }
    }

    void resetStream(std::uint16_t aStreamId) noexcept {
        const auto pending = myPending.find(aStreamId);
        if (pending == myPending.end()) {
            return;
        }

        myBufferedBytes -= pending->second.size();
        myPending.erase(pending);
    }

    void resetAll() noexcept {
        myPending.clear();
        myBufferedBytes = 0;
    }

    [[nodiscard]] std::size_t bufferedBytes() const noexcept {
        return myBufferedBytes;
    }

    // Sorted by stream ID so diagnostics and tests are deterministic.
    [[nodiscard]] std::vector<PendingStream> pendingStreams() const {
        std::vector<PendingStream> result;
        result.reserve(myPending.size());
        for (const auto& [streamId, bytes] : myPending) {
            result.push_back(PendingStream{streamId, bytes.size()});
        }
        std::sort(result.begin(), result.end(), [](const auto& aLeft, const auto& aRight) {
            return aLeft.myStreamId < aRight.myStreamId;
        });
        return result;
    }

private:
    using PendingMap = std::unordered_map<std::uint16_t, std::vector<std::byte>>;
    using PendingIterator = typename PendingMap::iterator;

    template <MessageCallback TOnMessage, SplitterErrorCallback TOnError>
    void feedUnbuffered(std::uint16_t aStreamId, bytespool::Bytes aPayload,
                        TOnMessage& aOnMessage, TOnError& aOnError) {
        std::size_t offset = 0;
        while (offset < aPayload.size()) {
            const bytespool::Bytes remaining = aPayload.subspan(offset);
            const bytespool::FrameResult result = myFramer.frame(remaining);

            if (result.isError()) {
                reportError(aStreamId, toSplitterError(result.error()), aOnError);
                return;
            }
            if (result.isNeedMore()) {
                if (remaining.size() >= TFramer::MaxFrameSize) {
                    reportError(aStreamId, SplitterError::InvalidFramerResult, aOnError);
                    return;
                }
                storePending(aStreamId, remaining, aOnError);
                return;
            }

            const std::size_t messageSize = result.length();
            if (!isValidCompleteLength(messageSize, remaining.size())) {
                reportError(aStreamId, SplitterError::InvalidFramerResult, aOnError);
                return;
            }

            std::invoke(aOnMessage, remaining.first(messageSize));
            offset += messageSize;
        }
    }

    template <MessageCallback TOnMessage, SplitterErrorCallback TOnError>
    void feedWithPending(std::uint16_t aStreamId, PendingIterator aPending,
                         bytespool::Bytes aPayload, TOnMessage& aOnMessage,
                         TOnError& aOnError) {
        std::size_t payloadOffset = 0;
        std::vector<std::byte>& buffered = aPending->second;

        while (true) {
            const bytespool::Bytes available{buffered.data(), buffered.size()};
            const bytespool::FrameResult result = myFramer.frame(available);

            if (result.isError()) {
                reportError(aStreamId, toSplitterError(result.error()), aOnError);
                return;
            }

            if (result.isComplete()) {
                const std::size_t messageSize = result.length();
                if (!isValidCompleteLength(messageSize, available.size())) {
                    reportError(aStreamId, SplitterError::InvalidFramerResult, aOnError);
                    return;
                }

                std::invoke(aOnMessage, available.first(messageSize));
                buffered.erase(buffered.begin(), buffered.begin() +
                    static_cast<std::ptrdiff_t>(messageSize));
                myBufferedBytes -= messageSize;

                if (buffered.empty()) {
                    myPending.erase(aPending);
                    if (payloadOffset < aPayload.size()) {
                        feedUnbuffered(aStreamId, aPayload.subspan(payloadOffset),
                                       aOnMessage, aOnError);
                    }
                    return;
                }
                continue;
            }

            if (buffered.size() >= TFramer::MaxFrameSize) {
                reportError(aStreamId, SplitterError::InvalidFramerResult, aOnError);
                return;
            }
            if (payloadOffset == aPayload.size()) {
                return;
            }

            const std::size_t bufferRoom = myLimits.myMaxBufferedBytes - myBufferedBytes;
            if (bufferRoom == 0) {
                reportError(aStreamId, SplitterError::BufferLimitExceeded, aOnError);
                return;
            }

            // A pending buffer contains only the head fragment. Add one byte
            // at a time until its boundary is known, then parse the remainder
            // of this payload directly so following complete messages stay
            // zero-copy instead of being swept into the carry-over vector.
            const auto nextByte = aPayload.begin() +
                static_cast<std::ptrdiff_t>(payloadOffset);
            buffered.push_back(*nextByte);
            ++myBufferedBytes;
            ++payloadOffset;
        }
    }

    template <SplitterErrorCallback TOnError>
    void storePending(std::uint16_t aStreamId, bytespool::Bytes aBytes,
                      TOnError& aOnError) {
        if (aBytes.size() > TFramer::MaxFrameSize) {
            reportError(aStreamId, SplitterError::InvalidFramerResult, aOnError);
            return;
        }
        if (myPending.size() >= myLimits.myMaxPendingStreams) {
            reportError(aStreamId, SplitterError::TooManyStreams, aOnError);
            return;
        }
        if (aBytes.size() > myLimits.myMaxBufferedBytes - myBufferedBytes) {
            reportError(aStreamId, SplitterError::BufferLimitExceeded, aOnError);
            return;
        }

        std::vector<std::byte> bytes(aBytes.begin(), aBytes.end());
        const auto [iterator, inserted] = myPending.emplace(aStreamId, std::move(bytes));
        if (!inserted) {
            reportError(aStreamId, SplitterError::InvalidFramerResult, aOnError);
            return;
        }
        myBufferedBytes += iterator->second.size();
    }

    template <SplitterErrorCallback TOnError>
    void reportError(std::uint16_t aStreamId, SplitterError aError,
                    TOnError& aOnError) {
        resetStream(aStreamId);
        std::invoke(aOnError, aError);
    }

    [[nodiscard]] static constexpr SplitterError toSplitterError(
        bytespool::ErrorCode aCode) noexcept {
        switch (aCode) {
            case bytespool::ErrorCode::FrameTooLarge:
                return SplitterError::FrameTooLarge;
            case bytespool::ErrorCode::FrameTooShort:
                return SplitterError::FrameTooShort;
            default:
                return SplitterError::InvalidFramerResult;
        }
    }

    [[nodiscard]] static constexpr bool isValidCompleteLength(
        std::size_t aLength, std::size_t aAvailable) noexcept {
        return aLength > 0 && aLength <= TFramer::MaxFrameSize && aLength <= aAvailable;
    }

    TFramer myFramer;
    SplitterLimits myLimits;
    PendingMap myPending;
    std::size_t myBufferedBytes{0};
};

}  // namespace ouch
