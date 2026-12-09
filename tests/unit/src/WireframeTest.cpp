#include <bytespool.hpp>

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

namespace {

using LengthField = bytespool::Field<std::uint16_t, 0>;
using TestFramer = bytespool::LengthPrefixedFramer<
    LengthField, 2, 16, bytespool::LengthMeaning::PayloadOnly>;

static_assert(bytespool::FramerPolicy<TestFramer>);
static_assert(bytespool::ByteSource<bytespool::SpanSource>);
static_assert(bytespool::severityOf(bytespool::ErrorCode::UnknownType) ==
              bytespool::Severity::Recoverable);
static_assert(bytespool::severityOf(bytespool::ErrorCode::FrameTooLarge) ==
              bytespool::Severity::Fatal);

}  // namespace

TEST(Wireframe, FrameResultFactoriesPreserveTheirPayloads) {
    EXPECT_EQ(bytespool::FrameResult::needMore().kind(),
              bytespool::FrameResult::Kind::NeedMore);
    EXPECT_EQ(bytespool::FrameResult::complete(7).length(), 7U);
    EXPECT_EQ(bytespool::FrameResult::failure(bytespool::ErrorCode::FrameTooLarge).error(),
              bytespool::ErrorCode::FrameTooLarge);
}

TEST(Wireframe, ReaderRejectsZeroChunkSize) {
    const std::vector<std::byte> input;
    EXPECT_THROW(
        (bytespool::StreamReader<bytespool::SpanSource, TestFramer>{
            bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{0}}),
        std::invalid_argument);
}
