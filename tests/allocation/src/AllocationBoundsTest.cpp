#include <bytespool/LengthPrefixedFramer.hpp>
#include <bytespool/SpanSource.hpp>
#include <bytespool/StreamBuffer.hpp>
#include <bytespool/StreamReader.hpp>

#include "ArrayAllocationCounter.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

#include <gtest/gtest.h>

TEST(StreamBufferAllocation, GrowthNeverExceedsTheConfiguredMaximum) {
    bytespool::StreamBuffer buffer{8, 64};

    bytespool::benchmarking::ScopedAllocationTracking tracking;
    auto reservation = buffer.prepareWrite(32);
    ASSERT_TRUE(reservation.has_value());
    EXPECT_LE(buffer.capacity(), 64U);
    buffer.cancelWrite();

    const auto allocations = tracking.snapshot();
    EXPECT_LE(allocations.myBytes, 64U);
}

TEST(StreamBufferAllocation, ReusingWarmedBufferDoesNotAllocate) {
    bytespool::StreamBuffer buffer{8, 64};
    auto warmUp = buffer.prepareWrite(32);
    ASSERT_TRUE(warmUp.has_value());
    buffer.cancelWrite();

    bytespool::benchmarking::ScopedAllocationTracking tracking;
    auto reservation = buffer.prepareWrite(32);
    ASSERT_TRUE(reservation.has_value());
    buffer.cancelWrite();

    const auto allocations = tracking.snapshot();
    EXPECT_EQ(allocations.myCount, 0U);
    EXPECT_EQ(allocations.myBytes, 0U);
}


TEST(StreamReaderAllocation, MapsBufferAllocationFailureToLimitExceeded) {
    using LengthField = bytespool::Field<std::uint16_t, 0>;
    using Framer = bytespool::LengthPrefixedFramer<
        LengthField, 2, 8, bytespool::LengthMeaning::PayloadOnly>;

    const std::array input{
        std::byte{0}, std::byte{2}, std::byte{0xAA}, std::byte{0xBB}};
    bytespool::StreamReader<bytespool::SpanSource, Framer> reader{
        bytespool::SpanSource{input}, Framer{}, bytespool::ReaderConfig{2}};

    // Ordering-dependent: the first read needs no allocation, so the injected
    // failure hits the buffer growth on the second read.
    bytespool::benchmarking::testing::failNextAllocationOnce();
    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext& aError) {
            EXPECT_EQ(aError.myCode, bytespool::ErrorCode::LimitExceeded);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::LimitExceeded);
    EXPECT_EQ(summary.myTrailingBytes, 2U);
    EXPECT_EQ(summary.myErrorsByCode[
        static_cast<std::size_t>(bytespool::ErrorCode::LimitExceeded)], 1U);
}
