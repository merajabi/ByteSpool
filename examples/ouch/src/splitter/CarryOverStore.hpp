/**
 * @file CarryOverStore.hpp
 * @brief Bounded storage for the incomplete message at the end of each stream.
 *
 * @details When a payload ends in the middle of a message, the missing bytes
 *          arrive in a later payload, so the beginning must be remembered per
 *          stream. This class owns that memory and is the only place that
 *          counts it. It maintains one invariant at all times:
 *
 *          bufferedBytes() == the sum of all stored fragment sizes
 *
 *          and enforces both SplitterLimits. Because every mutation goes
 *          through a handful of small member functions, the invariant can be
 *          checked by reading this one file.
 *
 *          The store knows nothing about message formats: it stores bytes, it
 *          does not decide when a message is complete.
 */

#pragma once

#include "SplitterError.hpp"
#include "SplitterLimits.hpp"

#include <bytespool/Types.hpp>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ouch {

/**
 * @brief Snapshot of one stream's incomplete-message state.
 *
 * Returned by CarryOverStore::pendingStreams() (and MessageSplitter::pendingStreams());
 * reports bytes retained for a stream, not the total size of the message being assembled.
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
 * @brief Per-stream carry-over storage with global byte and stream limits.
 *
 * A stream "has carry-over" when it holds at least one stored byte; streams
 * without carry-over are not in the store and cost nothing. Not thread-safe.
 */
class CarryOverStore {
public:
    /**
     * @brief Construct an empty store.
     * @param aLimits Byte and stream bounds enforced from now on.
     */
    explicit CarryOverStore(SplitterLimits aLimits) noexcept : myLimits(aLimits) {}

    /**
     * @brief Does the stream currently hold carry-over bytes?
     * @param aStreamId Stream to look up.
     * @return true if the stream has a stored, non-empty fragment.
     */
    [[nodiscard]] bool contains(std::uint16_t aStreamId) const noexcept {
        return myPending.contains(aStreamId);
    }

    /**
     * @brief View of the stream's stored fragment.
     * @param aStreamId Stream to look up.
     * @return The stored bytes, or an empty span if the stream has none.
     * @warning The view is invalidated by the next start(), append(),
     *          dropFront(), discard() or clear() call.
     */
    [[nodiscard]] bytespool::Bytes pending(std::uint16_t aStreamId) const noexcept {
        const auto entry = myPending.find(aStreamId);
        if (entry == myPending.end()) {
            return {};
        }
        return bytespool::Bytes{entry->second.data(), entry->second.size()};
    }

    /**
     * @brief Begin carry-over for a stream by copying its incomplete tail.
     * @param aStreamId Stream owning the bytes. Precondition: it has no carry-over.
     * @param aBytes Incomplete tail to retain (copied).
     * @return Success, or the first violated limit: TooManyStreams, then
     *         BufferLimitExceeded. On failure nothing is stored and no counter
     *         changes.
     *
     * The copy is made before the map is modified, so an allocation failure
     * leaves the store unchanged (strong exception safety).
     */
    [[nodiscard]] std::expected<void, SplitterError> start(std::uint16_t aStreamId,
                                                           bytespool::Bytes aBytes) {
        assert(!contains(aStreamId) && "start() requires a stream without carry-over");

        if (myPending.size() >= myLimits.myMaxPendingStreams) {
            return std::unexpected(SplitterError::TooManyStreams);
        }
        if (aBytes.size() > myLimits.myMaxBufferedBytes - myBufferedBytes) {
            return std::unexpected(SplitterError::BufferLimitExceeded);
        }

        std::vector<std::byte> bytes(aBytes.begin(), aBytes.end());
        const auto [entry, inserted] = myPending.try_emplace(aStreamId, std::move(bytes));
        assert(inserted && "start() requires a stream without carry-over");
        if (inserted) {
            myBufferedBytes += entry->second.size();
        }
        return {};
    }

    /**
     * @brief Append one byte to a stream's existing carry-over.
     * @param aStreamId Stream owning the carry-over. Precondition: contains().
     * @param aByte Byte to append.
     * @return Success, or BufferLimitExceeded if the global byte budget is used up.
     *
     * The counter is increased only after the byte was actually stored.
     */
    [[nodiscard]] std::expected<void, SplitterError> append(std::uint16_t aStreamId,
                                                            std::byte aByte) {
        const auto entry = myPending.find(aStreamId);
        assert(entry != myPending.end() && "append() requires existing carry-over");

        if (myBufferedBytes >= myLimits.myMaxBufferedBytes) {
            return std::unexpected(SplitterError::BufferLimitExceeded);
        }

        entry->second.push_back(aByte);
        ++myBufferedBytes;
        return {};
    }

    /**
     * @brief Remove the first aCount bytes of a stream's fragment (they were delivered).
     * @param aStreamId Stream owning the carry-over. Precondition: contains().
     * @param aCount Bytes to remove; at most pending(aStreamId).size().
     *
     * When the fragment becomes empty the stream's entry is erased, so a stream
     * with nothing buffered is never counted against myMaxPendingStreams. No throw.
     */
    void dropFront(std::uint16_t aStreamId, std::size_t aCount) noexcept {
        const auto entry = myPending.find(aStreamId);
        assert(entry != myPending.end() && "dropFront() requires existing carry-over");
        std::vector<std::byte>& bytes = entry->second;
        assert(aCount <= bytes.size());

        bytes.erase(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(aCount));
        myBufferedBytes -= aCount;
        if (bytes.empty()) {
            myPending.erase(entry);
        }
    }

    /**
     * @brief Discard carry-over for one stream, leaving all other streams intact.
     * @param aStreamId Stream whose incomplete message is discarded; a no-op if
     *        the stream has no carry-over.
     *
     * Removes the stream's retained bytes from the byte counter and its entry
     * from the map. No throw.
     */
    void discard(std::uint16_t aStreamId) noexcept {
        const auto entry = myPending.find(aStreamId);
        if (entry == myPending.end()) {
            return;
        }
        myBufferedBytes -= entry->second.size();
        myPending.erase(entry);
    }

    /**
     * @brief Discard carry-over for all streams and reset the byte counter to zero.
     *
     * No throw. Equivalent to discard() for every pending stream.
     */
    void clear() noexcept {
        myPending.clear();
        myBufferedBytes = 0;
    }

    /**
     * @brief Total incomplete message bytes currently retained across all streams.
     * @return Sum of carry-over bytes; always <= SplitterLimits::myMaxBufferedBytes.
     */
    [[nodiscard]] std::size_t bufferedBytes() const noexcept { return myBufferedBytes; }

    /**
     * @brief Snapshot of all streams holding incomplete data.
     * @return PendingStream entries sorted by stream ID so diagnostics and tests
     *         are deterministic (the underlying hash map has no stable order).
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

    SplitterLimits myLimits;         ///< Active carry-over byte and stream limits.
    PendingMap myPending;            ///< Per-stream incomplete-message byte buffers.
    std::size_t myBufferedBytes{0};  ///< Total retained bytes across all streams.
};

}  // namespace ouch

