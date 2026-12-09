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

TEST(Field, LayoutContainsOnlyDeclaredFields) {
    EXPECT_TRUE(Layout::contains<U8>());
    EXPECT_TRUE(Layout::contains<Text>());
    EXPECT_FALSE((Layout::contains<bytespool::Field<std::uint8_t, 99>>()));
}
