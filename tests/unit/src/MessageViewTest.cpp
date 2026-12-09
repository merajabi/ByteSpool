/**
 * @file MessageViewTest.cpp
 * @brief Unit tests for MessageView create/get validation and decoding.
 */

#include <bytespool/MessageView.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include <gtest/gtest.h>

namespace {
/**
 * @brief Converts an integer literal to std::byte for test fixtures.
 * @param[in] aValue Byte value in the 0..255 range.
 * @return Corresponding std::byte.
 */
std::byte byte(unsigned int aValue) { return static_cast<std::byte>(aValue); }
/// One-byte message type at offset 0.
using TypeField = bytespool::Field<std::uint8_t, 0>;
/// 32-bit share count at offset 1.
using SharesField = bytespool::Field<std::uint32_t, 1>;
/// Six-byte symbol text at offset 5.
using SymbolField = bytespool::CharField<5, 6>;
using MessageLayout = bytespool::Layout<TypeField, SharesField, SymbolField>;
}  // namespace

/**
 * @test
 * @brief Construction fails when the buffer is shorter than the layout minimum.
 *
 * @details Arrange: a 5-byte buffer against a layout requiring 11. Act: create.
 *          Assert: no value, error MessageTooShort.
 *
 * @par Why this matters
 * The size check is the only thing standing between a truncated frame and an
 * out-of-bounds read in get<>; it must reject before any decode runs.
 */
TEST(MessageView, RejectsMessageShorterThanItsLayout) {
    const std::array data{byte(1), byte(0), byte(0), byte(0), byte(2)};
    const auto view = bytespool::MessageView<MessageLayout>::create(data);
    ASSERT_FALSE(view.has_value());
    EXPECT_EQ(view.error(), bytespool::ErrorCode::MessageTooShort);
}

/**
 * @test
 * @brief Fields decode with correct types and only trailing padding is trimmed.
 *
 * @details Arrange: type 'E', 32-bit big-endian 42, text "AB" plus four pad
 *          spaces. Act: create and read each field. Assert: 'E', 42, "AB".
 *
 * @par Why this matters
 * Exercises the full decode path for all three field kinds and pins the
 * trailing-only trimming rule that distinguishes CharField from a generic
 * string trim.
 */
TEST(MessageView, ReadsTypedFieldsAndTrimsOnlyTrailingPadding) {
    const std::array data{
        byte('E'), byte(0), byte(0), byte(0), byte(42),
        byte('A'), byte('B'), byte(' '), byte(' '), byte(' '), byte(' ')};
    const auto view = bytespool::MessageView<MessageLayout>::create(data);
    ASSERT_TRUE(view.has_value());
    EXPECT_EQ(view->get<TypeField>(), static_cast<std::uint8_t>('E'));
    EXPECT_EQ(view->get<SharesField>(), 42U);
    EXPECT_EQ(view->get<SymbolField>(), std::string_view{"AB"});
}

/**
 * @test
 * @brief Leading and embedded padding characters are preserved verbatim.
 *
 * @details Arrange: a five-byte text field containing " A B " starting at
 *          offset 2 of the message. Act: create and read the text field.
 *          Assert: " A B" - the trailing space is dropped, the rest is intact.
 *
 * @par Why this matters
 * Padding is a fixed-width wire artefact, not whitespace to normalise; trimming
 * it anywhere but the end would silently alter payload values.
 */
TEST(MessageView, PreservesLeadingAndEmbeddedPadding) {
    using TextField = bytespool::CharField<2, 5>;
    using TextLayout = bytespool::Layout<TextField>;
    const std::array data{byte(0), byte(0), byte(' '), byte('A'), byte(' '), byte('B'), byte(' ')};
    const auto view = bytespool::MessageView<TextLayout>::create(data);
    ASSERT_TRUE(view.has_value());
    EXPECT_EQ(view->get<TextField>(), std::string_view{" A B"});
}
