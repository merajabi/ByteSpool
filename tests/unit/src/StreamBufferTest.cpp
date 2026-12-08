#include <bytespool.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <stdexcept>

#include <gtest/gtest.h>

namespace {

std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

bool writeBytes(bytespool::MutableBytes aDestination,
                const std::array<std::byte, 6>& aSource,
                std::size_t aCount) {
    if (aDestination.size() < aCount) {
        return false;
    }
    std::copy_n(aSource.begin(), aCount, aDestination.begin());
    return true;
}

}  // namespace

TEST(StreamBuffer, ConstructorRejectsInitialCapacityAboveMaximum) {
    EXPECT_THROW((bytespool::StreamBuffer{5, 4}), std::invalid_argument);
}

TEST(StreamBuffer, PrepareWriteReturnsTheAvailableWritableSpan) {
    bytespool::StreamBuffer buffer(4, 8);

    auto reservation = buffer.prepareWrite(2);

    ASSERT_TRUE(reservation.has_value());
    EXPECT_EQ(reservation->size(), 4U);
    buffer.commit(0);
    EXPECT_EQ(buffer.size(), 0U);
}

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
    buffer.commit(0);
}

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
    buffer.commit(0);
}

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
    buffer.commit(0);
}

TEST(StreamBuffer, GrowsFromZeroInitialCapacity) {
    bytespool::StreamBuffer buffer(0, 4);

    auto reservation = buffer.prepareWrite(1);

    ASSERT_TRUE(reservation.has_value());
    EXPECT_GE(reservation->size(), 1U);
    EXPECT_LE(buffer.capacity(), 4U);
    buffer.commit(0);
}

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

TEST(StreamBuffer, AllowsOnlyOneOutstandingReservation) {
    bytespool::StreamBuffer buffer(4, 8);

    auto reservation = buffer.prepareWrite(1);
    ASSERT_TRUE(reservation.has_value());

    EXPECT_THROW((void)buffer.prepareWrite(1), std::logic_error);
    buffer.commit(0);
}

TEST(StreamBuffer, RejectsCommitWithoutReservationAndOverCommit) {
    bytespool::StreamBuffer buffer(4, 8);

    EXPECT_THROW(buffer.commit(0), std::logic_error);

    auto reservation = buffer.prepareWrite(2);
    ASSERT_TRUE(reservation.has_value());
    EXPECT_THROW(buffer.commit(reservation->size() + 1), std::out_of_range);

    // The failed commit leaves the reservation intact, so it can be released.
    buffer.commit(0);
}

TEST(StreamBuffer, RejectsConsumingMoreThanReadableBytes) {
    bytespool::StreamBuffer buffer(4, 8);

    EXPECT_THROW(buffer.consume(1), std::out_of_range);
}

TEST(StreamBuffer, DoesNotAllowMutationDuringAWriteReservation) {
    bytespool::StreamBuffer buffer(4, 8);
    auto reservation = buffer.prepareWrite(1);
    ASSERT_TRUE(reservation.has_value());

    EXPECT_THROW(buffer.consume(0), std::logic_error);
    EXPECT_THROW(buffer.compact(), std::logic_error);
    buffer.commit(0);
}
