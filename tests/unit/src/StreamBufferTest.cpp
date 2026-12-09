/**
 * @file StreamBufferTest.cpp
 * @brief Unit tests for StreamBuffer reservation, growth, consume, and compaction.
 */

#include <bytespool/StreamBuffer.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <stdexcept>
#include <cstdint>
#include <random>
#include <vector>

#include <gtest/gtest.h>

namespace {

/**
 * @brief Converts an integer literal to std::byte for test fixtures.
 * @param[in] aValue Byte value in the 0..255 range.
 * @return Corresponding std::byte.
 */
std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

/**
 * @brief Copies up to aCount bytes from aSource into aDestination.
 * @param[in] aDestination Writable reservation.
 * @param[in] aSource Source bytes.
 * @param[in] aCount Number of bytes to copy.
 * @return true when both spans were large enough; false otherwise.
 */
bool writeBytes(bytespool::MutableBytes aDestination,
                bytespool::Bytes aSource, std::size_t aCount) {
    if (aDestination.size() < aCount || aSource.size() < aCount) {
        return false;
    }
    std::copy_n(aSource.begin(), aCount, aDestination.begin());
    return true;
}

}  // namespace

/**
 * @test
 * @brief Initial capacity above the maximum is a construction-time error.
 *
 * @details Arrange: none. Act: construct with initial 5, max 4. Assert:
 *          std::invalid_argument.
 *
 * @par Why this matters
 * Catching the misconfiguration at construction beats an allocation that
 * silently violates the stated ceiling on first use.
 */
TEST(StreamBuffer, ConstructorRejectsInitialCapacityAboveMaximum) {
    EXPECT_THROW((bytespool::StreamBuffer{5, 4}), std::invalid_argument);
}

/**
 * @test
 * @brief A reservation exposes the full writable tail, and cancelling it
 *        leaves the buffer empty.
 *
 * @details Arrange: capacity 4, max 8. Act: prepareWrite(2), then cancel.
 *          Assert: reserved size is 4 and readable size is 0.
 *
 * @par Why this matters
 * prepareWrite hands out the entire free tail, not the minimum; the reader
 * relies on that to fill in large chunks per source call.
 */
TEST(StreamBuffer, PrepareWriteReturnsTheAvailableWritableSpan) {
    bytespool::StreamBuffer buffer(4, 8);

    auto reservation = buffer.prepareWrite(2);

    ASSERT_TRUE(reservation.has_value());
    EXPECT_EQ(reservation->size(), 4U);
    buffer.cancelWrite();
    EXPECT_EQ(buffer.size(), 0U);
}

/**
 * @test
 * @brief commit publishes only the byte count actually written.
 *
 * @details Arrange: capacity 6, reserve, copy 4 bytes. Act: commit(3). Assert:
 *          readable size 3 and the first three bytes are 1, 2, 3.
 *
 * @par Why this matters
 * The reservation is larger than the data; committing the reservation size
 * instead of the written count would expose uninitialised tail bytes as message
 * data.
 */
TEST(StreamBuffer, CommitMakesOnlyWrittenBytesReadable) {
    bytespool::StreamBuffer buffer(6, 12);
    const std::array source{byte(1), byte(2), byte(3), byte(4), byte(5), byte(6)};

    auto reservation = buffer.prepareWrite(4);
    ASSERT_TRUE(reservation.has_value());
    ASSERT_TRUE(writeBytes(*reservation, source, 4));
    buffer.commit(3);

    ASSERT_EQ(buffer.size(), 3U);
    EXPECT_EQ(buffer.readable()[0], byte(1));
    EXPECT_EQ(buffer.readable()[1], byte(2));
    EXPECT_EQ(buffer.readable()[2], byte(3));
}

/**
 * @test
 * @brief consume drops leading bytes and re-bases the readable view.
 *
 * @details Arrange: 6 bytes committed. Act: consume(2). Assert: size 4, first
 *          readable byte is 3, last is 6.
 *
 * @par Why this matters
 * This is the per-frame advance; an off-by-one here desynchronises the framer
 * on every subsequent frame.
 */
TEST(StreamBuffer, ConsumeAdvancesTheReadableRange) {
    bytespool::StreamBuffer buffer(6, 12);
    const std::array source{byte(1), byte(2), byte(3), byte(4), byte(5), byte(6)};

    auto reservation = buffer.prepareWrite(6);
    ASSERT_TRUE(reservation.has_value());
    ASSERT_TRUE(writeBytes(*reservation, source, 6));
    buffer.commit(6);
    buffer.consume(2);

    ASSERT_EQ(buffer.size(), 4U);
    EXPECT_EQ(buffer.readable()[0], byte(3));
    EXPECT_EQ(buffer.readable()[3], byte(6));
}

/**
 * @test
 * @brief Draining the buffer resets both positions so the full capacity is
 *        writable again without growth.
 *
 * @details Arrange: capacity 4, max 8, fill and drain 4 bytes. Act:
 *          prepareWrite(4). Assert: reservation of size 4 succeeds.
 *
 * @par Why this matters
 * Without the reset the buffer would creep through the allocation and grow
 * despite having no unread data - a leak-like behaviour under steady traffic.
 */
TEST(StreamBuffer, FullyConsumedBufferResetsItsPositions) {
    bytespool::StreamBuffer buffer(4, 8);
    const std::array source{byte(1), byte(2), byte(3), byte(4), byte(5), byte(6)};

    auto reservation = buffer.prepareWrite(4);
    ASSERT_TRUE(reservation.has_value());
    ASSERT_TRUE(writeBytes(*reservation, source, 4));
    buffer.commit(4);
    buffer.consume(4);

    EXPECT_EQ(buffer.size(), 0U);
    auto nextWrite = buffer.prepareWrite(4);
    ASSERT_TRUE(nextWrite.has_value());
    EXPECT_EQ(nextWrite->size(), 4U);
    buffer.cancelWrite();
}

/**
 * @test
 * @brief compact moves unread bytes to offset 0 and reclaims the consumed prefix.
 *
 * @details Arrange: capacity 8 (== max), 6 bytes committed. Act: consume(2),
 *          compact. Assert: bytes 3..6 preserved in order and a 4-byte
 *          reservation becomes available without growth.
 *
 * @par Why this matters
 * Compaction is what lets a fixed-capacity buffer keep serving frames; if it
 * failed to reclaim the prefix the buffer would report LimitExceeded on valid
 * input.
 */
TEST(StreamBuffer, CompactPreservesUnreadBytesAndReclaimsPrefix) {
    bytespool::StreamBuffer buffer(8, 8);
    const std::array source{byte(1), byte(2), byte(3), byte(4), byte(5), byte(6)};

    auto reservation = buffer.prepareWrite(6);
    ASSERT_TRUE(reservation.has_value());
    ASSERT_TRUE(writeBytes(*reservation, source, 6));
    buffer.commit(6);
    buffer.consume(2);
    buffer.compact();

    ASSERT_EQ(buffer.size(), 4U);
    EXPECT_EQ(buffer.readable()[0], byte(3));
    EXPECT_EQ(buffer.readable()[1], byte(4));
    EXPECT_EQ(buffer.readable()[2], byte(5));
    EXPECT_EQ(buffer.readable()[3], byte(6));

    auto writable = buffer.prepareWrite(4);
    ASSERT_TRUE(writable.has_value());
    EXPECT_EQ(writable->size(), 4U);
    buffer.cancelWrite();
}

/**
 * @test
 * @brief Interleaved consume and compact calls keep the byte sequence intact.
 *
 * @details Arrange: 6 bytes committed. Act: consume(1), compact, consume(2),
 *          compact. Assert: the remaining 4, 5, 6 in order.
 *
 * @par Why this matters
 * compact must be idempotent with respect to already-compacted state; repeated
 * compactions must not drop or duplicate bytes.
 */
TEST(StreamBuffer, RepeatedCompactionPreservesTheRemainingSequence) {
    bytespool::StreamBuffer buffer(8, 8);
    const std::array source{byte(1), byte(2), byte(3), byte(4), byte(5), byte(6)};

    auto reservation = buffer.prepareWrite(6);
    ASSERT_TRUE(reservation.has_value());
    ASSERT_TRUE(writeBytes(*reservation, source, 6));
    buffer.commit(6);

    buffer.consume(1);
    buffer.compact();
    buffer.consume(2);
    buffer.compact();

    ASSERT_EQ(buffer.size(), 3U);
    EXPECT_EQ(buffer.readable()[0], byte(4));
    EXPECT_EQ(buffer.readable()[1], byte(5));
    EXPECT_EQ(buffer.readable()[2], byte(6));
}

/**
 * @test
 * @brief When the tail is too small, prepareWrite compacts before growing.
 *
 * @details Arrange: capacity 3, max 8, 3 bytes committed, consume(1). Act:
 *          prepareWrite(4). Assert: reservation of at least 4, capacity still
 *          within the cap, and the two unread bytes preserved.
 *
 * @par Why this matters
 * Compacting first avoids an unnecessary reallocation, which is the difference
 * between steady-state reuse and growing to the cap under normal traffic.
 */
TEST(StreamBuffer, PrepareWriteCompactsBeforeGrowing) {
    bytespool::StreamBuffer buffer(3, 8);
    const std::array source{byte(1), byte(2), byte(3), byte(4), byte(5), byte(6)};

    auto first = buffer.prepareWrite(3);
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(writeBytes(*first, source, 3));
    buffer.commit(3);
    buffer.consume(1);

    auto second = buffer.prepareWrite(4);
    ASSERT_TRUE(second.has_value());
    EXPECT_GE(second->size(), 4U);
    EXPECT_LE(buffer.capacity(), 8U);
    EXPECT_EQ(buffer.readable()[0], byte(2));
    EXPECT_EQ(buffer.readable()[1], byte(3));
    buffer.cancelWrite();
}

/**
 * @test
 * @brief A buffer starting with zero capacity grows on first use.
 *
 * @details Arrange: initial 0, max 4. Act: prepareWrite(1). Assert: at least
 *          one writable byte and capacity within the cap.
 *
 * @par Why this matters
 * Lazy growth is the default configuration; a divide-by-zero or a zero-size
 * allocation in the doubling path would surface only here.
 */
TEST(StreamBuffer, GrowsFromZeroInitialCapacity) {
    bytespool::StreamBuffer buffer(0, 4);

    auto reservation = buffer.prepareWrite(1);

    ASSERT_TRUE(reservation.has_value());
    EXPECT_GE(reservation->size(), 1U);
    EXPECT_LE(buffer.capacity(), 4U);
    buffer.cancelWrite();
}

/**
 * @test
 * @brief A write that cannot fit under the cap returns LimitExceeded and
 *        changes nothing.
 *
 * @details Arrange: capacity 3, max 4, 3 bytes committed. Act: prepareWrite(2).
 *          Assert: no value, LimitExceeded, size still 3, capacity still <= 4.
 *
 * @par Why this matters
 * The failure must be a clean, recoverable error - not a partial grow or a
 * corrupted read range - because it is how oversized frames are reported.
 */
TEST(StreamBuffer, RejectsWritesThatWouldExceedTheMaximumCapacity) {
    bytespool::StreamBuffer buffer(3, 4);
    const std::array source{byte(1), byte(2), byte(3), byte(4), byte(5), byte(6)};

    auto reservation = buffer.prepareWrite(3);
    ASSERT_TRUE(reservation.has_value());
    writeBytes(*reservation, source, 3);
    buffer.commit(3);

    auto rejected = buffer.prepareWrite(2);

    ASSERT_FALSE(rejected.has_value());
    EXPECT_EQ(rejected.error(), bytespool::ErrorCode::LimitExceeded);
    EXPECT_EQ(buffer.size(), 3U);
    EXPECT_LE(buffer.capacity(), 4U);
}

/**
 * @test
 * @brief A second prepareWrite while one is outstanding throws.
 *
 * @details Arrange: an active reservation. Act: prepareWrite again. Assert:
 *          std::logic_error.
 *
 * @par Why this matters
 * Two live views into the same storage would let a write invalidate the other
 * view; making the conflict a hard error keeps stale-pointer bugs out.
 */
TEST(StreamBuffer, AllowsOnlyOneOutstandingReservation) {
    bytespool::StreamBuffer buffer(4, 8);

    auto reservation = buffer.prepareWrite(1);
    ASSERT_TRUE(reservation.has_value());

    EXPECT_THROW((void)buffer.prepareWrite(1), std::logic_error);
    buffer.cancelWrite();
}

/**
 * @test
 * @brief commit without a reservation throws, and over-committing throws while
 *        leaving the reservation usable.
 *
 * @details Arrange: fresh buffer; then an active reservation. Act: commit(0)
 *          with none, then commit(size+1). Assert: std::logic_error, then
 *          std::out_of_range, then cancelWrite still succeeds.
 *
 * @par Why this matters
 * A rejected over-commit must not leave the buffer in a half-committed state;
 * the reservation staying releasable is what makes the error recoverable.
 */
TEST(StreamBuffer, RejectsCommitWithoutReservationAndOverCommit) {
    bytespool::StreamBuffer buffer(4, 8);

    EXPECT_THROW(buffer.commit(0), std::logic_error);

    auto reservation = buffer.prepareWrite(2);
    ASSERT_TRUE(reservation.has_value());
    EXPECT_THROW(buffer.commit(reservation->size() + 1), std::out_of_range);

    // The failed commit leaves the reservation intact, so it can be released.
    buffer.cancelWrite();
}

/**
 * @test
 * @brief Consuming more than is readable throws.
 *
 * @details Arrange: an empty buffer. Act: consume(1). Assert: std::out_of_range.
 *
 * @par Why this matters
 * Guards the read position against passing the write position, which would
 * underflow size() into a huge unsigned value.
 */
TEST(StreamBuffer, RejectsConsumingMoreThanReadableBytes) {
    bytespool::StreamBuffer buffer(4, 8);

    EXPECT_THROW(buffer.consume(1), std::out_of_range);
}

/**
 * @test
 * @brief consume and compact both throw while a reservation is outstanding.
 *
 * @details Arrange: an active reservation. Act: consume(0) and compact().
 *          Assert: std::logic_error for both.
 *
 * @par Why this matters
 * Even a zero-byte consume can trigger the position reset; any mutation during
 * a reservation can invalidate the outstanding view.
 */
TEST(StreamBuffer, DoesNotAllowMutationDuringAWriteReservation) {
    bytespool::StreamBuffer buffer(4, 8);
    auto reservation = buffer.prepareWrite(1);
    ASSERT_TRUE(reservation.has_value());

    EXPECT_THROW(buffer.consume(0), std::logic_error);
    EXPECT_THROW(buffer.compact(), std::logic_error);
    buffer.cancelWrite();
}

/**
 * @test
 * @brief cancelWrite drops the reservation without touching buffered bytes, and
 *        a second cancel throws.
 *
 * @details Arrange: 3 bytes committed, then a 4-byte reservation. Act: cancel,
 *          then cancel again. Assert: contents unchanged, second cancel throws
 *          std::logic_error.
 *
 * @par Why this matters
 * The reader cancels on short reads and around shutdown; contents must survive
 * that so no already-buffered frame is lost.
 */
TEST(StreamBuffer, CancelWriteReleasesReservationWithoutChangingContents) {
    bytespool::StreamBuffer buffer(8, 16);
    const std::array source{byte(1), byte(2), byte(3)};
    auto initial = buffer.prepareWrite(3);
    ASSERT_TRUE(initial.has_value());
    ASSERT_TRUE(writeBytes(*initial, source, source.size()));
    buffer.commit(source.size());

    auto reservation = buffer.prepareWrite(4);
    ASSERT_TRUE(reservation.has_value());
    buffer.cancelWrite();

    ASSERT_EQ(buffer.size(), source.size());
    EXPECT_TRUE(std::equal(buffer.readable().begin(), buffer.readable().end(),
                           source.begin(), source.end()));
    EXPECT_THROW(buffer.cancelWrite(), std::logic_error);
}

/**
 * @test
 * @brief Randomised operation sequence checked against a std::vector oracle.
 *
 * @details Arrange: capacity 8, max 256, a vector oracle, and a fixed-seed
 *          mt19937 (0xB17E5). Act: 3000 random operations - reserve+write,
 *          consume, compact, reserve+cancel - verifying after each. Assert:
 *          size, capacity bounds (capacity <= max, capacity >= size) and exact
 *          byte-for-byte equality with the oracle, plus LimitExceeded whenever
 *          the oracle predicts the write cannot fit.
 *
 * @par Why this matters
 * The invariants that matter (no byte loss, no reordering, capacity never above
 * the cap) are cross-operation invariants, not per-call ones. A fixed seed keeps
 * failures reproducible from the test name alone.
 */
TEST(StreamBuffer, ModelBasedOperationsPreserveTheByteSequence) {
    constexpr std::size_t maxCapacity = 256;
    bytespool::StreamBuffer buffer(8, maxCapacity);
    std::vector<std::byte> oracle;
    std::mt19937 random{0xB17E5U};

    const auto verify = [&] {
        EXPECT_EQ(buffer.size(), oracle.size());
        EXPECT_LE(buffer.capacity(), maxCapacity);
        EXPECT_GE(buffer.capacity(), buffer.size());
        EXPECT_TRUE(std::equal(buffer.readable().begin(), buffer.readable().end(),
                               oracle.begin(), oracle.end()));
    };

    for (std::size_t operation = 0; operation < 3000; ++operation) {
        switch (random() % 4U) {
            case 0U: {
                const std::size_t minimum = 1U + random() % 20U;
                auto reservation = buffer.prepareWrite(minimum);
                if (oracle.size() + minimum > maxCapacity) {
                    ASSERT_FALSE(reservation.has_value());
                    EXPECT_EQ(reservation.error(), bytespool::ErrorCode::LimitExceeded);
                    break;
                }

                ASSERT_TRUE(reservation.has_value());
                const std::size_t count = reservation->empty()
                    ? 0U
                    : static_cast<std::size_t>(random()) % (reservation->size() + 1U);
                for (std::size_t index = 0; index < count; ++index) {
                    const auto value = static_cast<unsigned int>(random() & 0xFFU);
                    (*reservation)[index] = byte(value);
                    oracle.push_back(byte(value));
                }
                buffer.commit(count);
                break;
            }
            case 1U: {
                const std::size_t count = oracle.empty()
                    ? 0U
                    : static_cast<std::size_t>(random()) % (oracle.size() + 1U);
                buffer.consume(count);
                oracle.erase(oracle.begin(), oracle.begin() + static_cast<std::ptrdiff_t>(count));
                break;
            }
            case 2U:
                buffer.compact();
                break;
            case 3U: {
                auto reservation = buffer.prepareWrite(1);
                if (reservation) {
                    buffer.cancelWrite();
                } else {
                    EXPECT_EQ(reservation.error(), bytespool::ErrorCode::LimitExceeded);
                }
                break;
            }
            default:
                FAIL() << "unreachable random operation";
        }
        verify();
    }
}
