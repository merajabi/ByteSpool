#include <bytespool/Field.hpp>

#include <cstddef>
#include <cstdint>
#include <string_view>

#include <gtest/gtest.h>

namespace {

using ByteField = bytespool::Field<std::uint8_t, 2>;
using WordField = bytespool::Field<std::uint16_t, 4>;
using TextField = bytespool::CharField<8, 6>;
using TestLayout = bytespool::Layout<ByteField, WordField, TextField>;

static_assert(bytespool::FixedWidthUnsigned<std::uint8_t>);
static_assert(bytespool::FixedWidthUnsigned<std::uint16_t>);
static_assert(bytespool::FixedWidthUnsigned<std::uint32_t>);
static_assert(bytespool::FixedWidthUnsigned<std::uint64_t>);
static_assert(bytespool::FixedWidthSigned<std::int8_t>);
static_assert(bytespool::FixedWidthSigned<std::int16_t>);
static_assert(bytespool::FixedWidthSigned<std::int32_t>);
static_assert(bytespool::FixedWidthSigned<std::int64_t>);
static_assert(!bytespool::FixedWidthInteger<int*>);

static_assert(ByteField::Offset == 2);
static_assert(ByteField::Size == 1);
static_assert(ByteField::End == 3);
static_assert(WordField::Offset == 4);
static_assert(WordField::Size == 2);
static_assert(WordField::End == 6);
static_assert(TextField::Offset == 8);
static_assert(TextField::Size == 6);
static_assert(TextField::End == 14);
static_assert(std::same_as<TextField::ValueType, std::string_view>);
static_assert(TestLayout::MinSize == 14);
static_assert(bytespool::FieldOf<ByteField, TestLayout>);
static_assert(bytespool::FieldOf<TextField, TestLayout>);
static_assert(!bytespool::FieldOf<bytespool::Field<std::uint8_t, 20>, TestLayout>);

}  // namespace

TEST(Field, LayoutMinimumSizeIsTheLargestFieldEnd) {
    EXPECT_EQ(TestLayout::MinSize, 14U);
}

TEST(Field, FixedWidthDescriptorsExposeTheirValueType) {
    EXPECT_TRUE((std::same_as<ByteField::ValueType, std::uint8_t>));
    EXPECT_TRUE((std::same_as<WordField::ValueType, std::uint16_t>));
}
