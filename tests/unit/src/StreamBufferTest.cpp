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

std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

bool writeBytes(bytespool::MutableBytes aDestination,
                bytespool::Bytes aSource, std::size_t aCount) {
    if (aDestination.size() < aCount || aSource.size() < aCount) {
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
    buffer.cancelWrite();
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
    buffer.cancelWrite();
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
    buffer.cancelWrite();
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
    buffer.cancelWrite();
}

TEST(StreamBuffer, GrowsFromZeroInitialCapacity) {
    bytespool::StreamBuffer buffer(0, 4);

    auto reservation = buffer.prepareWrite(1);

    ASSERT_TRUE(reservation.has_value());
    EXPECT_GE(reservation->size(), 1U);
    EXPECT_LE(buffer.capacity(), 4U);
    buffer.cancelWrite();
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
    buffer.cancelWrite();
}

TEST(StreamBuffer, RejectsCommitWithoutReservationAndOverCommit) {
    bytespool::StreamBuffer buffer(4, 8);

    EXPECT_THROW(buffer.commit(0), std::logic_error);

    auto reservation = buffer.prepareWrite(2);
    ASSERT_TRUE(reservation.has_value());
    EXPECT_THROW(buffer.commit(reservation->size() + 1), std::out_of_range);

    // The failed commit leaves the reservation intact, so it can be released.
    buffer.cancelWrite();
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
    buffer.cancelWrite();
}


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
