/**
 * @file MessageSplitter.hpp
 * @brief Per-stream message reassembly with bounded carry-over and zero-copy delivery.
 *
 * MessageSplitter turns a sequence of framed byte payloads (one feed per stream)
 * into complete-message callbacks. Messages already contiguous in a payload are
 * delivered as spans into that payload; a message spanning multiple feeds is
 * copied into a bounded per-stream carry-over buffer until its boundary is known.
 *
 * @details This class only decides the order of steps. The two things it relies
 *          on live elsewhere:
 *          - FrameScanner (FrameScanner.hpp) decides what the framer's answer means.
 *          - CarryOverStore (CarryOverStore.hpp) owns the retained bytes and
 *            enforces the limits.
 */

#pragma once

#include "CarryOverStore.hpp"
#include "FrameScanner.hpp"
#include "SplitterCallbacks.hpp"
#include "SplitterError.hpp"
#include "SplitterLimits.hpp"

#include <bytespool/FramerPolicy.hpp>
#include <bytespool/Types.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace ouch {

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
 *
 * @par Carry-over invariant
 * A stream's carry-over holds the beginning of exactly one incomplete message:
 * a prefix that the framer answered "need more" for.
 *
 * @note Not thread-safe. Callbacks must not call back into the same splitter.
 */
template <bytespool::FramerPolicy TFramer>
class MessageSplitter {
public:
    /**
     * @brief Construct a splitter with explicit resource bounds and framer.
     * @param aLimits Resource bounds for carry-over bytes and pending streams.
     * @param aFramer Framer policy instance (default-constructed if omitted).
     */
    explicit MessageSplitter(SplitterLimits aLimits, TFramer aFramer = TFramer{})
        : myScanner(std::move(aFramer)), myCarryOver(aLimits) {}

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
        if (!myCarryOver.contains(aStreamId)) {
            feedDirect(aStreamId, aPayload, aOnMessage, aOnError);
            return;
        }

        // If a callback throws while a partial message is being assembled,
        // discard it so a later feed cannot deliver the same message twice.
        try {
            completeCarryOver(aStreamId, aPayload, aOnMessage, aOnError);
        } catch (...) {
            myCarryOver.discard(aStreamId);
            throw;
        }
    }

    /**
     * @brief Discard carry-over for one stream, leaving all other streams intact.
     * @param aStreamId Stream whose incomplete message is discarded; a no-op if
     *        the stream has no carry-over.
     *
     * Removes the stream's retained bytes from the buffered-byte total and its
     * entry from the store. No throw.
     */
    void resetStream(std::uint16_t aStreamId) noexcept { myCarryOver.discard(aStreamId); }

    /**
     * @brief Discard carry-over for all streams and reset the byte counter to zero.
     *
     * No throw. Equivalent to resetStream() for every pending stream.
     */
    void resetAll() noexcept { myCarryOver.clear(); }

    /**
     * @brief Total incomplete message bytes currently retained across all streams.
     * @return Sum of carry-over bytes; always <= SplitterLimits::myMaxBufferedBytes.
     */
    [[nodiscard]] std::size_t bufferedBytes() const noexcept {
        return myCarryOver.bufferedBytes();
    }

    /**
     * @brief Snapshot of all streams holding incomplete data.
     * @return PendingStream entries sorted by stream ID so diagnostics and tests
     *         are deterministic.
     */
    [[nodiscard]] std::vector<PendingStream> pendingStreams() const {
        return myCarryOver.pendingStreams();
    }

private:
   /**
     * @brief Parse a payload for a stream that currently has no carry-over.
     * @tparam TOnMessage Complete-message callback (MessageCallback).
     * @tparam TOnError Error callback (SplitterErrorCallback).
     * @param aStreamId Stream the payload belongs to.
     * @param aPayload Bytes to parse.
     * @param aOnMessage Called once per complete message, in payload order.
     * @param aOnError Called on the first framing/limit error.
     *
     * Walks the payload by repeatedly shrinking a span of the bytes not yet
     * parsed, so no index arithmetic is needed. A Complete result is delivered
     * as a span directly into aPayload (zero-copy) before the span is advanced
     * past it. A NeedMore result means the rest of the payload is the start of
     * an incomplete message: it is copied into the carry-over store (which may
     * refuse it because of a limit) and parsing ends. A scan error is reported
     * and ends parsing.
     */
    template <MessageCallback TOnMessage, SplitterErrorCallback TOnError>
    void feedDirect(std::uint16_t aStreamId, bytespool::Bytes aPayload,
                    TOnMessage& aOnMessage, TOnError& aOnError) {
        bytespool::Bytes remaining = aPayload;
        while (!remaining.empty()) {
            const ScanResult scan = myScanner.scan(remaining);

            if (scan.isError()) {
                reportError(aStreamId, scan.error(), aOnError);
                return;
            }
            if (scan.isNeedMore()) {
                const auto stored = myCarryOver.start(aStreamId, remaining);
                if (!stored) {
                    reportError(aStreamId, stored.error(), aOnError);
                }
                return;
            }

            std::invoke(aOnMessage, remaining.first(scan.length()));
            remaining = remaining.subspan(scan.length());
        }
    }

    /**
     * @brief Complete a pending message using buffered head bytes plus new payload.
     * @tparam TOnMessage Complete-message callback (MessageCallback).
     * @tparam TOnError Error callback (SplitterErrorCallback).
     * @param aStreamId Stream owning the carry-over. Precondition: it has carry-over.
     * @param aPayload New bytes for the stream.
     * @param aOnMessage Called once per complete message, in order.
     * @param aOnError Called on the first framing/limit error.
     *
     * Scans the stored head each iteration. On a complete result the message is
     * delivered from the stored bytes and those bytes are dropped. Once the
     * store is empty for this stream, the payload bytes not yet used are handed
     * to feedDirect(), so a following complete message is delivered zero-copy
     * instead of being swept into the carry-over. While the boundary is unknown,
     * one payload byte is moved into the carry-over per iteration, respecting
     * the global byte limit; a head that reaches MaxFrameSize without completing
     * is an error (detected by FrameScanner).
     *
     * The not-yet-used part of the payload is tracked as a shrinking span
     * (unread), never as an index, so "how many bytes are left" is always
     * unread.size() and cannot underflow.
     */
    template <MessageCallback TOnMessage, SplitterErrorCallback TOnError>
    void completeCarryOver(std::uint16_t aStreamId, bytespool::Bytes aPayload,
                           TOnMessage& aOnMessage, TOnError& aOnError) {
        bytespool::Bytes unread = aPayload;  // payload bytes not yet moved into the carry-over

        while (true) {
            const bytespool::Bytes head = myCarryOver.pending(aStreamId);
            const ScanResult scan = myScanner.scan(head);

            if (scan.isError()) {
                reportError(aStreamId, scan.error(), aOnError);
                return;
            }

            if (scan.isComplete()) {
                std::invoke(aOnMessage, head.first(scan.length()));
                myCarryOver.dropFront(aStreamId, scan.length());

                if (!myCarryOver.contains(aStreamId)) {
                    feedDirect(aStreamId, unread, aOnMessage, aOnError);
                    return;
                }
                continue;
            }

            // The boundary is still unknown: take one more payload byte.
            if (unread.empty()) {
                return;
            }
            const auto appended = myCarryOver.append(aStreamId, unread.front());
            if (!appended) {
                reportError(aStreamId, appended.error(), aOnError);
                return;
            }
            unread = unread.subspan(1);
        }
    }

    /**
     * @brief Discard a stream's carry-over and report the failure.
     * @tparam TOnError Error callback (SplitterErrorCallback).
     * @param aStreamId Stream whose incomplete message is discarded.
     * @param aError Failure category to report.
     * @param aOnError Callback receiving the failure.
     *
     * Discards first so no partial message survives an error, then invokes the
     * callback. The callback exception, if any, propagates; this method itself
     * does not suppress it.
     */
    template <SplitterErrorCallback TOnError>
    void reportError(std::uint16_t aStreamId, SplitterError aError, TOnError& aOnError) {
        myCarryOver.discard(aStreamId);
        std::invoke(aOnError, aError);
    }

    FrameScanner<TFramer> myScanner;  ///< Framer wrapper that validates every answer.
    CarryOverStore myCarryOver;       ///< Retained fragments and their limits.
};

}  // namespace ouch

