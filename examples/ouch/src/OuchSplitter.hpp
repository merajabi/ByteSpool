/**
 * @file OuchSplitter.hpp
 * @brief Per-stream message reassembly with bounded carry-over and zero-copy delivery.
 *
 * MessageSplitter turns a sequence of framed byte payloads (one feed per stream)
 * into complete-message callbacks. Messages already contiguous in a payload are
 * delivered as spans into that payload; a message spanning multiple feeds is
 * copied into a bounded per-stream carry-over buffer until its boundary is known.
 */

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

/**
 * @brief Resource bounds enforced by MessageSplitter.
 *
 * Two independent limits: one on total retained bytes across all streams, one
 * on how many streams may hold incomplete data at once. Exceeding either raises
 * a SplitterError through the error callback rather than growing without bound.
 */
struct SplitterLimits {
    /// @brief Total incomplete message bytes retained across all streams.
    std::size_t myMaxBufferedBytes;   // Total incomplete bytes across all streams.
    /// @brief Maximum number of streams holding incomplete data simultaneously.
    std::size_t myMaxPendingStreams;  // Streams currently holding incomplete data.
};

/// @brief Default bounds: 1 MiB of carry-over bytes and 64 pending streams.
inline constexpr SplitterLimits DefaultSplitterLimits{1U << 20U, 64};

/**
 * @brief Failure categories reported by MessageSplitter.
 *
 * FrameTooLarge/FrameTooShort mirror framer ErrorCode values; the remaining
 * values describe invalid framer output or an exceeded resource bound.
 */
enum class SplitterError {
    FrameTooLarge,        ///< Framer declared a frame larger than MaxFrameSize.
    FrameTooShort,        ///< Framer declared a frame too short to be valid.
    InvalidFramerResult,  ///< Framer output inconsistent with available bytes or limits.
    BufferLimitExceeded,  ///< Retained bytes would exceed SplitterLimits::myMaxBufferedBytes.
    TooManyStreams        ///< New pending stream would exceed SplitterLimits::myMaxPendingStreams.
};

/**
 * @brief Snapshot of one stream's incomplete-message state.
 *
 * Returned by MessageSplitter::pendingStreams(); reports bytes retained for a
 * stream, not the total size of the message being assembled.
 */
struct PendingStream {
    /// @brief Identifier of the stream holding incomplete data.
    std::uint16_t myStreamId;
    /// @brief Number of carry-over bytes currently retained for the stream.
    std::size_t myPendingBytes;

    /// @brief Value equality; two snapshots match when both fields match.
    friend constexpr bool operator==(const PendingStream&, const PendingStream&) = default;
};

/**
 * @brief Concept for a complete-message callback.
 * @tparam TCallback Callable invocable with a read-only bytespool::Bytes span.
 *
 * The span is a view into caller-supplied payload or carry-over storage; it must
 * not be retained beyond the callback invocation.
 */
template <typename TCallback>
concept MessageCallback = std::invocable<TCallback&, bytespool::Bytes>;

/**
 * @brief Concept for a splitter-error callback.
 * @tparam TCallback Callable invocable with a SplitterError value.
 */
template <typename TCallback>
concept SplitterErrorCallback = std::invocable<TCallback&, SplitterError>;

/**
 * @brief Reassembles message fragments independently for each stream.
 * @tparam TFramer Framer policy (bytespool::FramerPolicy) exposing MaxFrameSize
 *         and a frame() method; must allow at least one byte per message.
 *
 * Complete messages already contiguous in the supplied payload are delivered
 * zero-copy: the callback receives a span directly into the caller's payload.
 * A message that spans feeds is copied into a bounded carry-over buffer; only
 * the head fragment is retained, and a single byte is added at a time until the
 * boundary is known, after which the rest of the payload is parsed directly so
 * following complete messages also stay zero-copy. The byte limit counts
 * retained message bytes; stream bookkeeping is bounded by maxPendingStreams.
 *
 * Each stream ID has its own carry-over buffer and limits are shared globally,
 * so feeds and resets for one stream do not disturb another stream's state.
 * Errors discard the affected stream's carry-over before notifying the caller;
 * callback exceptions propagate, and an exception while completing a pending
 * message discards that stream's carry-over so the message cannot be delivered
 * twice on a later feed.
 */
template <bytespool::FramerPolicy TFramer>
class MessageSplitter {
    static_assert(TFramer::MaxFrameSize > 0,
                  "a message framer must allow at least one byte");

public:
    /**
     * @brief Construct a splitter with explicit resource bounds and framer.
     * @param aLimits Resource bounds for carry-over bytes and pending streams.
     * @param aFramer Framer policy instance (default-constructed if omitted).
     */
    explicit MessageSplitter(SplitterLimits aLimits, TFramer aFramer = TFramer{})
        : myFramer(std::move(aFramer)), myLimits(aLimits) {}

    /**
     * @brief Feed one payload of framed bytes for a stream.
     * @tparam TOnMessage Complete-message callback (MessageCallback).
     * @tparam TOnError Error callback (SplitterErrorCallback).
     * @param aStreamId Stream this payload belongs to; state is isolated per ID.
     * @param aPayload Bytes to parse; need not end on a message boundary.
     * @param aOnMessage Called once per complete message, in payload order.
     * @param aOnError Called on the first framing/limit error; parsing of this
     *        payload stops and the stream's carry-over is discarded.
     *
     * If the stream has no carry-over, parsing starts directly on aPayload.
     * Otherwise buffered head bytes are combined with payload bytes until a
     * message completes. Message bytes include the length prefix; the view is
     * valid only for the duration of the callback. Callback exceptions propagate
     * to the caller. If a callback throws while a partial message is being
     * assembled, that stream's carry-over is discarded so a later feed cannot
     * deliver the same message twice.
     */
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

    /**
     * @brief Discard carry-over for one stream, leaving all other streams intact.
     * @param aStreamId Stream whose incomplete message is discarded; a no-op if
     *        the stream has no carry-over.
     *
     * Removes the stream's retained bytes from myBufferedBytes and its entry
     * from myPending. No throw.
     */
    void resetStream(std::uint16_t aStreamId) noexcept {
        const auto pending = myPending.find(aStreamId);
        if (pending == myPending.end()) {
            return;
        }

        myBufferedBytes -= pending->second.size();
        myPending.erase(pending);
    }

    /**
     * @brief Discard carry-over for all streams and reset the byte counter to zero.
     *
     * No throw. Equivalent to resetStream() for every pending stream.
     */
    void resetAll() noexcept {
        myPending.clear();
        myBufferedBytes = 0;
    }

    /**
     * @brief Total incomplete message bytes currently retained across all streams.
     * @return Sum of carry-over bytes; always <= SplitterLimits::myMaxBufferedBytes.
     */
    [[nodiscard]] std::size_t bufferedBytes() const noexcept {
        return myBufferedBytes;
    }

    /**
     * @brief Snapshot of all streams holding incomplete data.
     * @return PendingStream entries sorted by stream ID so diagnostics and tests
     *         are deterministic.
     */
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
    /// @brief Per-stream carry-over storage: stream ID to its incomplete head bytes.
    using PendingMap = std::unordered_map<std::uint16_t, std::vector<std::byte>>;
    /// @brief Iterator into PendingMap for a stream with carry-over.
    using PendingIterator = typename PendingMap::iterator;

    /**
     * @brief Parse a payload for a stream that currently has no carry-over.
     * @tparam TOnMessage Complete-message callback (MessageCallback).
     * @tparam TOnError Error callback (SplitterErrorCallback).
     * @param aStreamId Stream the payload belongs to.
     * @param aPayload Bytes to parse.
     * @param aOnMessage Called once per complete message, in payload order.
     * @param aOnError Called on the first framing/limit error.
     *
     * Walks remaining bytes with TFramer::frame(). A NeedMore result whose
     * remaining bytes reach MaxFrameSize is reported as InvalidFramerResult
     * (the framer cannot legitimately ask for more past the maximum); otherwise
     * the tail is stored as carry-over. Complete results are validated against
     * available bytes and delivered as spans directly into aPayload (zero-copy)
     * before advancing the offset.
     */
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

    /**
     * @brief Complete a pending message using buffered head bytes plus new payload.
     * @tparam TOnMessage Complete-message callback (MessageCallback).
     * @tparam TOnError Error callback (SplitterErrorCallback).
     * @param aStreamId Stream owning the carry-over.
     * @param aPending Iterator to that stream's carry-over vector.
     * @param aPayload New bytes for the stream.
     * @param aOnMessage Called once per complete message, in order.
     * @param aOnError Called on the first framing/limit error.
     *
     * Re-frames the buffered head each iteration. On a complete result the
     * message is delivered from the carry-over vector, its bytes are erased,
     * and myBufferedBytes is reduced. Once the buffer empties the stream entry
     * is removed and any unconsumed payload is handed to feedUnbuffered(), so
     * a following complete message is delivered zero-copy instead of being
     * swept into the carry-over. While the boundary is unknown, one payload
     * byte is appended per iteration, respecting the global byte limit; a
     * buffer reaching MaxFrameSize without a complete frame is an error.
     */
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

    /**
     * @brief Copy a stream's incomplete tail into bounded carry-over storage.
     * @tparam TOnError Error callback (SplitterErrorCallback).
     * @param aStreamId Stream owning the bytes.
     * @param aBytes Incomplete tail; must be shorter than TFramer::MaxFrameSize.
     * @param aOnError Called with the first violated limit, if any.
     *
     * Enforces, in order: MaxFrameSize (InvalidFramerResult), pending-stream
     * count (TooManyStreams), and remaining global byte budget
     * (BufferLimitExceeded). The bytes are copied into a new per-stream vector;
     * a duplicate stream entry is reported as InvalidFramerResult. On success
     * myBufferedBytes grows by the retained byte count. Per-stream isolation
     * is preserved: only this stream's entry is created.
     */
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

    /**
     * @brief Discard a stream's carry-over and report the failure.
     * @tparam TOnError Error callback (SplitterErrorCallback).
     * @param aStreamId Stream whose incomplete message is discarded.
     * @param aError Failure category to report.
     *
     * Calls resetStream() first so no partial message survives an error, then
     * invokes the callback. The callback exception, if any, propagates; this
     * method itself does not suppress it.
     */
    template <SplitterErrorCallback TOnError>
    void reportError(std::uint16_t aStreamId, SplitterError aError,
                    TOnError& aOnError) {
        resetStream(aStreamId);
        std::invoke(aOnError, aError);
    }

    /**
     * @brief Translate a framer ErrorCode into a SplitterError.
     * @param aCode Framer error code.
     * @return FrameTooLarge or FrameTooShort for the matching codes, otherwise
     *         InvalidFramerResult. No throw.
     */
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

    /**
     * @brief Validate a complete frame length against the framer and available bytes.
     * @param aLength Length reported by the framer, in bytes.
     * @param aAvailable Bytes actually present in the parsed span.
     * @return true only when 0 < aLength <= TFramer::MaxFrameSize and the frame
     *         fits within aAvailable. No throw.
     */
    [[nodiscard]] static constexpr bool isValidCompleteLength(
        std::size_t aLength, std::size_t aAvailable) noexcept {
        return aLength > 0 && aLength <= TFramer::MaxFrameSize && aLength <= aAvailable;
    }

    TFramer myFramer;                    ///< Framer policy used to find message boundaries.
    SplitterLimits myLimits;             ///< Active carry-over byte and stream limits.
    PendingMap myPending;                ///< Per-stream incomplete-message byte buffers.
    std::size_t myBufferedBytes{0};      ///< Total retained bytes across all streams.
};

}  // namespace ouch
