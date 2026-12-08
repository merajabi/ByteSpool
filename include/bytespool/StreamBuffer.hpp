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

// Owns the unread portion of a byte stream and provides a single writable
// reservation for the next source read. The logical allocation never exceeds
// MaxCapacity; no views are retained by this class.
class StreamBuffer {
public:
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
    // Moving transfers the storage and any outstanding write reservation.
    // Previously obtained views remain tied to the transferred allocation and
    // must thereafter be used only with the destination object.
    StreamBuffer(StreamBuffer&& aOther) noexcept {
        moveFrom(std::move(aOther));
    }

    StreamBuffer& operator=(StreamBuffer&& aOther) noexcept {
        if (this != &aOther) {
            moveFrom(std::move(aOther));
        }
        return *this;
    }

    // Reserves all currently available writable storage, ensuring at least
    // aMinSize contiguous bytes.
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

    // Commits the number of bytes actually written into the reserved span.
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

    // Releases an unused reservation without changing the readable range.
    void cancelWrite() {
        if (!myHasReservation) {
            throw std::logic_error("cancelWrite called without a write reservation");
        }
        myReservedSize = 0;
        myHasReservation = false;
    }

    [[nodiscard]] Bytes readable() const noexcept {
        const std::byte* readStart = myStorage.get();
        if (readStart != nullptr) {
            readStart += myReadPosition;
        }
        return Bytes{readStart, size()};
    }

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

    // Moves unread bytes to the beginning of the allocation. Call between
    // processing and the next source read, never while a view is in use.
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

    [[nodiscard]] std::size_t size() const noexcept {
        return myWritePosition - myReadPosition;
    }

    // Returns the currently allocated byte count, not the allocator's
    // bookkeeping or any implementation-specific metadata.
    [[nodiscard]] std::size_t capacity() const noexcept { return myCapacity; }

private:
    void moveFrom(StreamBuffer&& aOther) noexcept {
        myStorage = std::move(aOther.myStorage);
        myReadPosition = std::exchange(aOther.myReadPosition, 0);
        myWritePosition = std::exchange(aOther.myWritePosition, 0);
        myCapacity = std::exchange(aOther.myCapacity, 0);
        myMaxCapacity = std::exchange(aOther.myMaxCapacity, 0);
        myReservedSize = std::exchange(aOther.myReservedSize, 0);
        myHasReservation = std::exchange(aOther.myHasReservation, false);
    }

    [[nodiscard]] std::size_t writableSize() const noexcept {
        return myCapacity - myWritePosition;
    }

    void ensureNoReservation() const {
        if (myHasReservation) {
            throw std::logic_error("buffer mutation while a write reservation is active");
        }
    }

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

    std::unique_ptr<std::byte[]> myStorage;
    std::size_t myReadPosition{0};
    std::size_t myWritePosition{0};
    std::size_t myCapacity{0};
    std::size_t myMaxCapacity{0};
    std::size_t myReservedSize{0};
    bool myHasReservation{false};
};

}  // namespace bytespool
