/**
 * @file FramerTest.cpp
 * @brief Unit tests for FrameResult and the LengthPrefixedFramer state machine.
 */

#include <bytespool/LengthPrefixedFramer.hpp>
#include <bytespool/FramerPolicy.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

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

/// uint16 length at offset 0, two-byte header, 8-byte frame cap, payload-only length.
using PayloadLengthField = bytespool::Field<std::uint16_t, 0>;
using PayloadFramer = bytespool::LengthPrefixedFramer<
    PayloadLengthField, 2, 8, bytespool::LengthMeaning::PayloadOnly>;

/// uint16 length at offset 1, four-byte header, 8-byte frame cap, whole-frame length.
using WholeLengthField = bytespool::Field<std::uint16_t, 1>;
using WholeFrameFramer = bytespool::LengthPrefixedFramer<
    WholeLengthField, 4, 8, bytespool::LengthMeaning::WholeFrame>;

/// uint64 length, eight-byte header, 64-byte cap, used to test wide comparisons.
using WideLengthField = bytespool::Field<std::uint64_t, 0>;
using WidePayloadFramer = bytespool::LengthPrefixedFramer<
    WideLengthField, 8, 64, bytespool::LengthMeaning::PayloadOnly>;

static_assert(bytespool::FramerPolicy<PayloadFramer>);
static_assert(PayloadFramer::HeaderSize == 2);
static_assert(PayloadFramer::MaxFrameSize == 8);
static_assert(bytespool::UnsignedField<PayloadLengthField>);

}  // namespace

/**
 * @test
 * @brief A partial header yields NeedMore rather than a length read.
 *
 * @details Arrange: one byte where a two-byte header is required. Act: frame.
 *          Assert: Kind::NeedMore.
 *
 * @par Why this matters
 * Reading the length field before the whole header is present would decode
 * arbitrary bytes as a length and mis-frame the stream.
 */
TEST(Framer, RequiresTheCompleteFixedHeaderBeforeReadingLength) {
    const std::array data{byte(0x00)};

    const auto result = PayloadFramer{}.frame(data);

    EXPECT_EQ(result.kind(), bytespool::FrameResult::Kind::NeedMore);
}

/**
 * @test
 * @brief A declared payload that is only partially buffered yields NeedMore.
 *
 * @details Arrange: header declaring 3 payload bytes, only 2 present. Act:
 *          frame. Assert: Kind::NeedMore.
 *
 * @par Why this matters
 * Frames must be handed to callbacks whole; a short view would let handlers
 * read past the frame's logical end.
 */
TEST(Framer, RequiresAllBytesOfADeclaredPayload) {
    const std::array data{byte(0x00), byte(0x03), byte(0xAA), byte(0xBB)};

    const auto result = PayloadFramer{}.frame(data);

    EXPECT_EQ(result.kind(), bytespool::FrameResult::Kind::NeedMore);
}

/**
 * @test
 * @brief A fully buffered payload reports Complete with header+payload length.
 *
 * @details Arrange: header declaring 3 bytes plus exactly 3 payload bytes.
 *          Act: frame. Assert: Kind::Complete and length 5, i.e. length counts
 *          the header for payload-only framing.
 *
 * @par Why this matters
 * The reported length drives buffer consumption; an off-by-header error would
 * leave the header in the buffer and desynchronise every later frame.
 */
TEST(Framer, CompletesWhenTheEntireFrameIsAvailable) {
    const std::array data{
        byte(0x00), byte(0x03), byte(0xAA), byte(0xBB), byte(0xCC)};

    const auto result = PayloadFramer{}.frame(data);

    EXPECT_EQ(result.kind(), bytespool::FrameResult::Kind::Complete);
    EXPECT_EQ(result.length(), 5U);
}

/**
 * @test
 * @brief A zero-length payload still forms a valid header-only frame.
 *
 * @details Arrange: header bytes 0x00 0x00. Act: frame. Assert: Complete with
 *          length 2 (header only).
 *
 * @par Why this matters
 * Empty payloads are legitimate for keepalive/control frames; rejecting them
 * would also make the framer's zero-length guard unreachable by valid input.
 */
TEST(Framer, AcceptsAZeroLengthPayload) {
    const std::array data{byte(0x00), byte(0x00)};

    const auto result = PayloadFramer{}.frame(data);

    EXPECT_EQ(result.kind(), bytespool::FrameResult::Kind::Complete);
    EXPECT_EQ(result.length(), 2U);
}

/**
 * @test
 * @brief The largest payload that fits the configured cap is accepted.
 *
 * @details Arrange: MaxFrameSize 8, header 2, so payload 6 is the ceiling.
 *          Act: frame a full 8-byte frame. Assert: Complete, length 8.
 *
 * @par Why this matters
 * The boundary between accepted and rejected payload sizes is where an
 * off-by-one in the cap comparison would live; this pins it to an exact value.
 */
TEST(Framer, AcceptsTheLargestConfiguredPayload) {
    const std::array data{
        byte(0x00), byte(0x06), byte(0x01), byte(0x02),
        byte(0x03), byte(0x04), byte(0x05), byte(0x06)};

    const auto result = PayloadFramer{}.frame(data);

    EXPECT_EQ(result.kind(), bytespool::FrameResult::Kind::Complete);
    EXPECT_EQ(result.length(), 8U);
}

/**
 * @test
 * @brief A payload one byte over the cap is rejected as FrameTooLarge.
 *
 * @details Arrange: header declaring 7 payload bytes with a 2-byte header and
 *          8-byte cap. Act: frame. Assert: Error with FrameTooLarge.
 *
 * @par Why this matters
 * Oversized declarations must fail fast at framing time instead of driving the
 * reader to allocate unbounded buffer space.
 */
TEST(Framer, RejectsPayloadThatWouldExceedTheMaximumFrameSize) {
    const std::array data{byte(0x00), byte(0x07)};

    const auto result = PayloadFramer{}.frame(data);

    ASSERT_EQ(result.kind(), bytespool::FrameResult::Kind::Error);
    EXPECT_EQ(result.error(), bytespool::ErrorCode::FrameTooLarge);
}

/**
 * @test
 * @brief Whole-frame framing waits for the fixed header even when the length
 *        field itself is already present.
 *
 * @details Arrange: 3 bytes with a 4-byte header whose length field sits at
 *          offset 1. Act: frame. Assert: NeedMore.
 *
 * @par Why this matters
 * Guards the invariant that framing never reads a length from an incomplete
 * header, including when the length field is not at offset 0.
 */
TEST(Framer, WaitsForTheWholeHeaderEvenWhenTheLengthFieldIsPresent) {
    const std::array data{byte(0xAA), byte(0x00), byte(0x06)};

    const auto result = WholeFrameFramer{}.frame(data);

    EXPECT_EQ(result.kind(), bytespool::FrameResult::Kind::NeedMore);
}

/**
 * @test
 * @brief A whole-frame length smaller than the header is FrameTooShort.
 *
 * @details Arrange: declared length 3 with a 4-byte header. Act: frame.
 *          Assert: Error with FrameTooShort.
 *
 * @par Why this matters
 * A length below the header size cannot describe any frame; treating it as
 * NeedMore would stall the reader forever on unframeable input.
 */
TEST(Framer, WholeFrameLengthCannotBeSmallerThanTheHeader) {
    const std::array data{byte(0xAA), byte(0x00), byte(0x03), byte(0xBB)};

    const auto result = WholeFrameFramer{}.frame(data);

    ASSERT_EQ(result.kind(), bytespool::FrameResult::Kind::Error);
    EXPECT_EQ(result.error(), bytespool::ErrorCode::FrameTooShort);
}

/**
 * @test
 * @brief A whole-frame length above the cap is FrameTooLarge.
 *
 * @details Arrange: declared length 9 with an 8-byte cap. Act: frame. Assert:
 *          Error with FrameTooLarge.
 *
 * @par Why this matters
 * Whole-frame mode must apply the same cap as payload-only mode, otherwise the
 * buffer growth ceiling can be bypassed by switching length semantics.
 */
TEST(Framer, WholeFrameLengthCannotExceedTheMaximum) {
    const std::array data{byte(0xAA), byte(0x00), byte(0x09), byte(0xBB)};

    const auto result = WholeFrameFramer{}.frame(data);

    ASSERT_EQ(result.kind(), bytespool::FrameResult::Kind::Error);
    EXPECT_EQ(result.error(), bytespool::ErrorCode::FrameTooLarge);
}

/**
 * @test
 * @brief In whole-frame mode the declared length is the total frame size, not
 *        header plus payload.
 *
 * @details Arrange: declared length 6 with 5 bytes buffered, then a 6-byte
 *          buffer. Act: frame both. Assert: NeedMore, then Complete with
 *          length 6.
 *
 * @par Why this matters
 * The two LengthMeaning modes differ by exactly this arithmetic; confusing them
 * mis-sizes every frame and corrupts the stream.
 */
TEST(Framer, WholeFrameUsesTheDeclaredLengthAsTheTotalFrameSize) {
    const std::array data{
        byte(0xAA), byte(0x00), byte(0x06), byte(0xBB),
        byte(0x10)};

    const auto result = WholeFrameFramer{}.frame(data);

    ASSERT_EQ(result.kind(), bytespool::FrameResult::Kind::NeedMore);

    const std::array completeData{
        byte(0xAA), byte(0x00), byte(0x06), byte(0xBB),
        byte(0x10), byte(0x20)};
    const auto complete = WholeFrameFramer{}.frame(completeData);
    EXPECT_EQ(complete.kind(), bytespool::FrameResult::Kind::Complete);
    EXPECT_EQ(complete.length(), 6U);
}

/**
 * @test
 * @brief A 64-bit length too large for the cap is rejected without truncation.
 *
 * @details Arrange: an all-0xFF 64-bit length with a 64-byte cap. Act: frame.
 *          Assert: Error with FrameTooLarge.
 *
 * @par Why this matters
 * Comparing in the field's native unsigned type before narrowing prevents a
 * wrap-around that would turn a huge length into a small, "acceptable" one.
 */
TEST(Framer, ComparesWideLengthInItsNativeUnsignedTypeBeforeConverting) {
    const std::array data{
        byte(0xFF), byte(0xFF), byte(0xFF), byte(0xFF),
        byte(0xFF), byte(0xFF), byte(0xFF), byte(0xFF)};

    const auto result = WidePayloadFramer{}.frame(data);

    ASSERT_EQ(result.kind(), bytespool::FrameResult::Kind::Error);
    EXPECT_EQ(result.error(), bytespool::ErrorCode::FrameTooLarge);
}


/**
 * @test
 * @brief Whole-frame framing accepts the exact header size and exact cap size.
 *
 * @details Arrange: a frame whose declared length equals the header size (4),
 *          then one whose declared length equals the cap (8). Act: frame both.
 *          Assert: both Complete, with lengths 4 and 8.
 *
 * @par Why this matters
 * Both bounds are inclusive; an off-by-one at either end would reject valid
 * control frames or silently accept frames over the cap.
 */
TEST(Framer, WholeFrameAcceptsHeaderSizeAndMaximumSizeBoundaries) {
    const std::array headerOnly{byte(0xAA), byte(0x00), byte(0x04), byte(0xBB)};
    const auto minimum = WholeFrameFramer{}.frame(headerOnly);
    ASSERT_TRUE(minimum.isComplete());
    EXPECT_EQ(minimum.length(), 4U);

    const std::array maximum{
        byte(0xAA), byte(0x00), byte(0x08), byte(0xBB),
        byte(0x01), byte(0x02), byte(0x03), byte(0x04)};
    const auto maximumResult = WholeFrameFramer{}.frame(maximum);
    ASSERT_TRUE(maximumResult.isComplete());
    EXPECT_EQ(maximumResult.length(), 8U);
}
