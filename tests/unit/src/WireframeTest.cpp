/**
 * @file WireframeTest.cpp
 * @brief Wireframe-level integration tests over the public umbrella header.
 */

#include <bytespool.hpp>

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

namespace {

/**
 * @brief One-byte length field at offset 0, two-byte header, 16-byte cap,
 *        payload-only length semantics.
 */
using LengthField = bytespool::Field<std::uint16_t, 0>;

/**
 * @brief Framer pairing @ref LengthField with a 2-byte header and 16-byte cap.
 */
using TestFramer = bytespool::LengthPrefixedFramer<
    LengthField, 2, 16, bytespool::LengthMeaning::PayloadOnly>;

static_assert(bytespool::FramerPolicy<TestFramer>);
static_assert(bytespool::ByteSource<bytespool::SpanSource>);
static_assert(bytespool::severityOf(bytespool::ErrorCode::UnknownType) ==
              bytespool::Severity::Recoverable);
static_assert(bytespool::severityOf(bytespool::ErrorCode::FrameTooLarge) ==
              bytespool::Severity::Fatal);

}  // namespace

/**
 * @test
 * @brief The three FrameResult factories produce the kind, length, or error they are built with.
 *
 * @details Arrange: none. Act: needMore(), complete(7), and failure(FrameTooLarge).
 *          Assert: Kind::NeedMore, length 7, and error FrameTooLarge respectively.
 *
 * @par Why this matters
 * The factories are the only way framers report outcomes; a swapped field here
 * would make a real frame look like an error, or vice versa.
 */
TEST(Wireframe, FrameResultFactoriesPreserveTheirPayloads) {
    EXPECT_EQ(bytespool::FrameResult::needMore().kind(),
              bytespool::FrameResult::Kind::NeedMore);
    EXPECT_EQ(bytespool::FrameResult::complete(7).length(), 7U);
    EXPECT_EQ(bytespool::FrameResult::failure(bytespool::ErrorCode::FrameTooLarge).error(),
              bytespool::ErrorCode::FrameTooLarge);
}

/**
 * @test
 * @brief A zero chunk size is rejected when constructing a StreamReader.
 *
 * @details Arrange: an empty input span. Act: construct a StreamReader with
 *          ReaderConfig{0}. Assert: std::invalid_argument.
 *
 * @par Why this matters
 * A zero growth unit would stall every read, so the configuration must be
 * invalid rather than merely awkward.
 */
TEST(Wireframe, ReaderRejectsZeroChunkSize) {
    const std::vector<std::byte> input;
    EXPECT_THROW(
        (bytespool::StreamReader<bytespool::SpanSource, TestFramer>{
            bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{0}}),
        std::invalid_argument);
}
