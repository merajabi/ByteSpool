/**
 * @file AllocationBoundsTest.cpp
 * @brief Verifies the reader pipeline stays within allocation bounds in steady state.
 */

#include <bytespool/LengthPrefixedFramer.hpp>
#include <bytespool/SpanSource.hpp>
#include <bytespool/StreamBuffer.hpp>
#include <bytespool/StreamReader.hpp>

#include "suite/AllocationCounter.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

#include <gtest/gtest.h>

/**
 * @test
 * @brief Growth respects the configured maximum allocation.
 *
 * @details Arrange: a StreamBuffer with initial capacity 8 and MaxCapacity 64,
 *          with allocation tracking active. Act: prepareWrite(32), then cancel.
 *          Assert: logical capacity is at most 64 and the bytes allocated during
 *          that single growth are at most 64.
 *
 * @par Why this matters
 * This is the allocation-side counterpart of the buffer's capacity invariant:
 * a request within the cap must not silently allocate beyond it.
 */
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

/**
 * @test
 * @brief Once the buffer has grown, steady-state reuse allocates nothing.
 *
 * @details Arrange: warm the buffer with prepareWrite(32)/cancelWrite so it
 *          reaches the needed capacity. Act: repeat prepareWrite(32)/cancelWrite
 *          with tracking active. Assert: allocation count and bytes are both 0.
 *
 * @par Why this matters
 * Per-frame allocations are the cost this library exists to remove. Growth must
 * be a one-time event, not a per-read tax.
 */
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

/**
 * @test
 * @brief A failed buffer growth becomes LimitExceeded instead of an uncaught
 *        bad_alloc.
 *
 * @details Arrange: a 4-byte stream with a 2-byte chunk size and a framer whose
 *          cap is 8; call failNextAllocationOnce() so the next allocation
 *          throws. Act: run the reader. Assert: status LimitExceeded, 2 trailing
 *          bytes, one error with that code, and onError saw the same code.
 *
 * @par Why this matters
 * Allocation failure inside growth is an expected runtime condition, not an
 * exceptional one. It must be reported through the same error channel as a cap
 * violation, with the unconsumed bytes retained for recovery.
 * @note Ordering-dependent by design: the first read needs no allocation, so
 *       the injected failure hits buffer growth on the second read.
 */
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
