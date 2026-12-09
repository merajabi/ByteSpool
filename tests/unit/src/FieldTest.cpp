/**
 * @file FieldTest.cpp
 * @brief Unit tests for Field/CharField/Layout static descriptors and constraints.
 */

#include <bytespool/Field.hpp>

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include <gtest/gtest.h>

namespace {
using U8 = bytespool::Field<std::uint8_t, 0>;
using U16 = bytespool::Field<std::uint16_t, 1>;
using I32 = bytespool::Field<std::int32_t, 4>;
using Text = bytespool::CharField<8, 5>;
using Layout = bytespool::Layout<U8, U16, I32, Text>;

// Compile-time contract: offsets, sizes and End are derived, never hand-written.
static_assert(U8::Offset == 0);
static_assert(U8::Size == 1);
static_assert(U16::End == 3);
static_assert(I32::End == 8);
static_assert(Text::End == 13);
static_assert(Layout::MinSize == 13);
static_assert(bytespool::FieldOf<Text, Layout>);
static_assert(!bytespool::FieldOf<bytespool::Field<std::uint8_t, 99>, Layout>);
static_assert(bytespool::UnsignedField<U16>);
static_assert(!bytespool::UnsignedField<I32>);
static_assert(std::same_as<Text::ValueType, std::string_view>);
}  // namespace

/**
 * @test
 * @brief Layout membership answers correctly for declared and foreign fields.
 *
 * @details Arrange: a layout of U8, U16, I32, Text. Act: query contains<> for
 *          U8, Text and for a field type that is not in the layout. Assert:
 *          true, true, false.
 *
 * @par Why this matters
 * contains<> backs the FieldOf concept that gates MessageView::get; a wrong
 * answer either rejects valid field access or admits out-of-layout reads.
 */
TEST(Field, LayoutContainsOnlyDeclaredFields) {
    EXPECT_TRUE(Layout::contains<U8>());
    EXPECT_TRUE(Layout::contains<Text>());
    EXPECT_FALSE((Layout::contains<bytespool::Field<std::uint8_t, 99>>()));
}
