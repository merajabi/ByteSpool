/**
 * @file StreamBuffer.hpp
 * @brief Growable contiguous byte buffer with a single write reservation.
 */

#pragma once

#include "Error.hpp"
#include "Types.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <expected>
#include <memory>
#include <stdexcept>
#include <utility>

namespace bytespool {

/**
 * @brief Owns the unread portion of a byte stream and serves one writable
 *        reservation for the next source read.
 *
 * @details Storage is a single contiguous allocation; the readable range is
 *          `[myReadPosition, myWritePosition)`. The logical allocation never
 *          exceeds MaxCapacity and the class retains no views of its own, so
 *          the only outstanding views are the ones handed to callers.
 *
 *          Growth doubles capacity (starting at 1 byte) until MaxCapacity, and
 *          never shrinks. A write reservation is exclusive: no resize,
 *          compaction, or consumption is permitted while it is outstanding.
 *
 * @par Design rationale
 * A single contiguous allocation keeps every frame a single span, which avoids
 * scatter/gather handling in the reader and lets the framer inspect a frame
 * header and payload in one view. The hard MaxCapacity ceiling turns runaway
 * growth into an ErrorCode::LimitExceeded value instead of unbounded memory use.
 */
class StreamBuffer {
public:
    /**
     * @brief Constructs a buffer with an initial and a hard capacity limit.
     * @param[in] aInitialCapacity Bytes allocated up front; may be 0 for lazy growth.
     * @param[in] aMaxCapacity Hard upper bound on allocated bytes.
     * @throws std::invalid_argument if aInitialCapacity exceeds aMaxCapacity.
     */
    StreamBuffer(std::size_t aInitialCapacity, std::size_t aMaxCapacity)
        : myMaxCapacity(aMaxCapacity) {
        if (aInitialCapacity > aMaxCapacity) {
            throw std::invalid_argument("initial capacity exceeds maximum capacity");
        }

        if (aInitialCapacity > 0) {
            myStorage = std::make_unique_for_overwrite<std::byte[]>(aInitialCapacity);
            myCapacity = aInitialCapacity;
        }
    }

    StreamBuffer(const StreamBuffer&) = delete;
    StreamBuffer& operator=(const StreamBuffer&) = delete;

    /**
     * @brief Move-constructs, transferring storage and any outstanding reservation.
     * @param[in,out] aOther Buffer to move from; left empty with zero capacity.
     * @note Views obtained before the move stay bound to the transferred
     *       allocation and must only be used with the destination object.
     */
    StreamBuffer(StreamBuffer&& aOther) noexcept {
        moveFrom(std::move(aOther));
    }

    /**
     * @brief Move-assigns, transferring storage and any outstanding reservation.
     * @param[in,out] aOther Buffer to move from; left empty with zero capacity.
     * @return Reference to this buffer.
     */
    StreamBuffer& operator=(StreamBuffer&& aOther) noexcept {
        if (this != &aOther) {
            moveFrom(std::move(aOther));
        }
        return *this;
    }

    /**
     * @brief Reserves all currently writable storage, guaranteeing at least
     *        aMinSize contiguous bytes.
     *
     * @details Compacts the unread bytes first when they block the requested
     *          size, grows the allocation when necessary, then hands out the
     *          entire free tail as the reservation.
     *
     * @param[in] aMinSize Minimum number of contiguous bytes required.
     * @return The reserved writable span on success, or
     *         ErrorCode::LimitExceeded when the request cannot fit under
     *         MaxCapacity.
     * @throws std::logic_error if a reservation is already outstanding.
     * @post On success a reservation is active; call commit or cancelWrite.
     */
    [[nodiscard]] std::expected<MutableBytes, ErrorCode>
    prepareWrite(std::size_t aMinSize) {
        ensureNoReservation();

        if (writableSize() < aMinSize && myReadPosition > 0) {
            compact();
        }

        // The unread bytes must remain in the buffer while the requested write
        // space is made available.
        if (aMinSize > myMaxCapacity - myWritePosition) {
            return std::unexpected(ErrorCode::LimitExceeded);
        }

        const std::size_t requiredSize = myWritePosition + aMinSize;
        if (requiredSize > myCapacity) {
            growTo(requiredSize);
        }

        myReservedSize = writableSize();
        myHasReservation = true;

        std::byte* writeStart = myStorage.get();
        if (writeStart != nullptr) {
            writeStart += myWritePosition;
        }

        return MutableBytes{writeStart, myReservedSize};
    }

    /**
     * @brief Commits a successful write into the reserved span.
     * @param[in] aBytesWritten Number of bytes actually written; must not exceed
     *            the reserved size.
     * @throws std::logic_error if no reservation is active.
     * @throws std::out_of_range if aBytesWritten exceeds the reservation.
     * @post The reservation is released and the committed bytes become readable.
     */
    void commit(std::size_t aBytesWritten) {
        if (!myHasReservation) {
            throw std::logic_error("commit called without a write reservation");
        }
        if (aBytesWritten > myReservedSize) {
            throw std::out_of_range("committed byte count exceeds write reservation");
        }

        myWritePosition += aBytesWritten;
        myReservedSize = 0;
        myHasReservation = false;
    }

    /**
     * @brief Releases an unused reservation without changing the readable range.
     * @throws std::logic_error if no reservation is active.
     */
    void cancelWrite() {
        if (!myHasReservation) {
            throw std::logic_error("cancelWrite called without a write reservation");
        }
        myReservedSize = 0;
        myHasReservation = false;
    }

    /**
     * @brief Returns the currently readable bytes.
     * @return Span over unread bytes; empty when nothing is buffered.
     * @note The span is invalidated by the next reservation, commit, consume,
     *       compact, or growth.
     */
    [[nodiscard]] Bytes readable() const noexcept {
        const std::byte* readStart = myStorage.get();
        if (readStart != nullptr) {
            readStart += myReadPosition;
        }
        return Bytes{readStart, size()};
    }

    /**
     * @brief Drops already-processed bytes from the front of the buffer.
     * @param[in] aBytes Number of leading readable bytes to discard.
     * @throws std::logic_error if a write reservation is active.
     * @throws std::out_of_range if aBytes exceeds the readable size.
     * @post When the buffer becomes fully consumed, read and write positions reset to 0.
     */
    void consume(std::size_t aBytes) {
        ensureNoReservation();
        if (aBytes > size()) {
            throw std::out_of_range("consumed byte count exceeds readable size");
        }

        myReadPosition += aBytes;
        if (myReadPosition == myWritePosition) {
            myReadPosition = 0;
            myWritePosition = 0;
        }
    }

    /**
     * @brief Moves unread bytes to the beginning of the allocation.
     * @throws std::logic_error if a write reservation is active.
     * @note Call between frame processing and the next source read, never while
     *       a caller-visible view is still in use.
     */
    void compact() {
        ensureNoReservation();

        if (myReadPosition == 0) {
            return;
        }

        const std::size_t remaining = size();
        if (remaining > 0) {
            std::memmove(myStorage.get(), myStorage.get() + myReadPosition, remaining);
        }

        myReadPosition = 0;
        myWritePosition = remaining;
    }

    /**
     * @brief Returns the number of unread bytes currently buffered.
     * @return Readable byte count.
     */
    [[nodiscard]] std::size_t size() const noexcept {
        return myWritePosition - myReadPosition;
    }

    /**
     * @brief Returns the allocated byte count, not allocator bookkeeping or
     *        implementation-specific metadata.
     * @return Current capacity in bytes.
     */
    [[nodiscard]] std::size_t capacity() const noexcept { return myCapacity; }

private:
    /**
     * @brief Transfers all state out of aOther, leaving it empty.
     * @param[in,out] aOther Source buffer.
     */
    void moveFrom(StreamBuffer&& aOther) noexcept {
        myStorage = std::move(aOther.myStorage);
        myReadPosition = std::exchange(aOther.myReadPosition, 0);
        myWritePosition = std::exchange(aOther.myWritePosition, 0);
        myCapacity = std::exchange(aOther.myCapacity, 0);
        myMaxCapacity = std::exchange(aOther.myMaxCapacity, 0);
        myReservedSize = std::exchange(aOther.myReservedSize, 0);
        myHasReservation = std::exchange(aOther.myHasReservation, false);
    }

    /**
     * @brief Returns the free tail beyond the write position.
     * @return Number of bytes available after already-buffered data.
     */
    [[nodiscard]] std::size_t writableSize() const noexcept {
        return myCapacity - myWritePosition;
    }

    /**
     * @brief Rejects any mutation while a write reservation is outstanding.
     * @throws std::logic_error if a reservation is active.
     */
    void ensureNoReservation() const {
        if (myHasReservation) {
            throw std::logic_error("buffer mutation while a write reservation is active");
        }
    }

    /**
     * @brief Grows the allocation to at least aRequiredSize, capped at MaxCapacity.
     * @param[in] aRequiredSize Minimum capacity needed.
     * @throws std::logic_error if the growth calculation cannot satisfy the request.
     * @note Doubling growth keeps amortized copy cost linear. Unread bytes are
     *       copied verbatim; the read position is preserved so existing offsets
     *       inside the buffer stay valid.
     */
    void growTo(std::size_t aRequiredSize) {
        std::size_t newCapacity = myCapacity;
        if (newCapacity == 0) {
            newCapacity = 1;
        } else if (newCapacity <= myMaxCapacity - newCapacity) {
            newCapacity *= 2;
        } else {
            newCapacity = myMaxCapacity;
        }

        newCapacity = std::max(newCapacity, aRequiredSize);
        newCapacity = std::min(newCapacity, myMaxCapacity);

        if (newCapacity < aRequiredSize) {
            throw std::logic_error("internal buffer growth calculation failed");
        }

        auto newStorage = std::make_unique_for_overwrite<std::byte[]>(newCapacity);
        if (myWritePosition > 0) {
            std::memcpy(newStorage.get(), myStorage.get(), myWritePosition);
        }

        myStorage = std::move(newStorage);
        myCapacity = newCapacity;
    }

    std::unique_ptr<std::byte[]> myStorage;  ///< Contiguous backing allocation.
    std::size_t myReadPosition{0};           ///< Offset of the first unread byte.
    std::size_t myWritePosition{0};          ///< Offset one past the last buffered byte.
    std::size_t myCapacity{0};               ///< Allocated bytes.
    std::size_t myMaxCapacity{0};            ///< Hard allocation ceiling.
    std::size_t myReservedSize{0};           ///< Bytes handed out by prepareWrite.
    bool myHasReservation{false};            ///< Whether a write reservation is active.
};

}  // namespace bytespool
