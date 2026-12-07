#include <bytespool.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

#include <gtest/gtest.h>

namespace {

std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

using PayloadLengthField = bytespool::Field<std::uint16_t, 0>;
using PayloadFramer = bytespool::LengthPrefixedFramer<
    PayloadLengthField, 2, 8, bytespool::LengthMeaning::PayloadOnly>;

using WholeLengthField = bytespool::Field<std::uint16_t, 1>;
using WholeFrameFramer = bytespool::LengthPrefixedFramer<
    WholeLengthField, 4, 8, bytespool::LengthMeaning::WholeFrame>;

using WideLengthField = bytespool::Field<std::uint64_t, 0>;
using WidePayloadFramer = bytespool::LengthPrefixedFramer<
    WideLengthField, 8, 64, bytespool::LengthMeaning::PayloadOnly>;

static_assert(bytespool::FramerPolicy<PayloadFramer>);
static_assert(PayloadFramer::HeaderSize == 2);
static_assert(PayloadFramer::MaxFrameSize == 8);
static_assert(bytespool::UnsignedField<PayloadLengthField>);

}  // namespace

TEST(Framer, RequiresTheCompleteFixedHeaderBeforeReadingLength) {
    const std::array data{byte(0x00)};

    const auto result = PayloadFramer{}.frame(data);

    EXPECT_EQ(result.myKind, bytespool::FrameResult::Kind::NeedMore);
}

TEST(Framer, RequiresAllBytesOfADeclaredPayload) {
    const std::array data{byte(0x00), byte(0x03), byte(0xAA), byte(0xBB)};

    const auto result = PayloadFramer{}.frame(data);

    EXPECT_EQ(result.myKind, bytespool::FrameResult::Kind::NeedMore);
}

TEST(Framer, CompletesWhenTheEntireFrameIsAvailable) {
    const std::array data{
        byte(0x00), byte(0x03), byte(0xAA), byte(0xBB), byte(0xCC)};

    const auto result = PayloadFramer{}.frame(data);

    EXPECT_EQ(result.myKind, bytespool::FrameResult::Kind::Complete);
    EXPECT_EQ(result.myLength, 5U);
}

TEST(Framer, AcceptsAZeroLengthPayload) {
    const std::array data{byte(0x00), byte(0x00)};

    const auto result = PayloadFramer{}.frame(data);

    EXPECT_EQ(result.myKind, bytespool::FrameResult::Kind::Complete);
    EXPECT_EQ(result.myLength, 2U);
}

TEST(Framer, AcceptsTheLargestConfiguredPayload) {
    const std::array data{
        byte(0x00), byte(0x06), byte(0x01), byte(0x02),
        byte(0x03), byte(0x04), byte(0x05), byte(0x06)};

    const auto result = PayloadFramer{}.frame(data);

    EXPECT_EQ(result.myKind, bytespool::FrameResult::Kind::Complete);
    EXPECT_EQ(result.myLength, 8U);
}

TEST(Framer, RejectsPayloadThatWouldExceedTheMaximumFrameSize) {
    const std::array data{byte(0x00), byte(0x07)};

    const auto result = PayloadFramer{}.frame(data);

    ASSERT_EQ(result.myKind, bytespool::FrameResult::Kind::Error);
    EXPECT_EQ(result.myError, bytespool::ErrorCode::FrameTooLarge);
}

TEST(Framer, WaitsForTheWholeHeaderEvenWhenTheLengthFieldIsPresent) {
    const std::array data{byte(0xAA), byte(0x00), byte(0x06)};

    const auto result = WholeFrameFramer{}.frame(data);

    EXPECT_EQ(result.myKind, bytespool::FrameResult::Kind::NeedMore);
}

TEST(Framer, WholeFrameLengthCannotBeSmallerThanTheHeader) {
    const std::array data{byte(0xAA), byte(0x00), byte(0x03), byte(0xBB)};

    const auto result = WholeFrameFramer{}.frame(data);

    ASSERT_EQ(result.myKind, bytespool::FrameResult::Kind::Error);
    EXPECT_EQ(result.myError, bytespool::ErrorCode::FrameTooShort);
}

TEST(Framer, WholeFrameLengthCannotExceedTheMaximum) {
    const std::array data{byte(0xAA), byte(0x00), byte(0x09), byte(0xBB)};

    const auto result = WholeFrameFramer{}.frame(data);

    ASSERT_EQ(result.myKind, bytespool::FrameResult::Kind::Error);
    EXPECT_EQ(result.myError, bytespool::ErrorCode::FrameTooLarge);
}

TEST(Framer, WholeFrameUsesTheDeclaredLengthAsTheTotalFrameSize) {
    const std::array data{
        byte(0xAA), byte(0x00), byte(0x06), byte(0xBB),
        byte(0x10)};

    const auto result = WholeFrameFramer{}.frame(data);

    ASSERT_EQ(result.myKind, bytespool::FrameResult::Kind::NeedMore);

    const std::array completeData{
        byte(0xAA), byte(0x00), byte(0x06), byte(0xBB),
        byte(0x10), byte(0x20)};
    const auto complete = WholeFrameFramer{}.frame(completeData);
    EXPECT_EQ(complete.myKind, bytespool::FrameResult::Kind::Complete);
    EXPECT_EQ(complete.myLength, 6U);
}

TEST(Framer, ComparesWideLengthInItsNativeUnsignedTypeBeforeConverting) {
    const std::array data{
        byte(0xFF), byte(0xFF), byte(0xFF), byte(0xFF),
        byte(0xFF), byte(0xFF), byte(0xFF), byte(0xFF)};

    const auto result = WidePayloadFramer{}.frame(data);

    ASSERT_EQ(result.myKind, bytespool::FrameResult::Kind::Error);
    EXPECT_EQ(result.myError, bytespool::ErrorCode::FrameTooLarge);
}

TEST(Framer, BufferCanGrowBeyondTheInitialReadChunkForALargeFrame) {
    bytespool::StreamBuffer buffer(2, 10);

    auto headerWrite = buffer.prepareWrite(2);
    ASSERT_TRUE(headerWrite.has_value());
    (*headerWrite)[0] = byte(0x00);
    (*headerWrite)[1] = byte(0x06);
    buffer.commit(2);

    EXPECT_EQ(PayloadFramer{}.frame(buffer.readable()).myKind,
              bytespool::FrameResult::Kind::NeedMore);

    auto payloadWrite = buffer.prepareWrite(6);
    ASSERT_TRUE(payloadWrite.has_value());
    ASSERT_GE(payloadWrite->size(), 6U);
    for (std::size_t index = 0; index < 6; ++index) {
        (*payloadWrite)[index] = byte(static_cast<unsigned int>(index + 1));
    }
    buffer.commit(6);

    const auto result = PayloadFramer{}.frame(buffer.readable());
    EXPECT_EQ(result.myKind, bytespool::FrameResult::Kind::Complete);
    EXPECT_EQ(result.myLength, 8U);
    EXPECT_GE(buffer.capacity(), 8U);
    EXPECT_LE(buffer.capacity(), 10U);
}
