#include <bytespool/MessageView.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <type_traits>

#include <gtest/gtest.h>

namespace {

std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

using U8 = bytespool::Field<std::uint8_t, 0>;
using U16 = bytespool::Field<std::uint16_t, 1>;
using U32 = bytespool::Field<std::uint32_t, 3>;
using U64 = bytespool::Field<std::uint64_t, 7>;
using I8 = bytespool::Field<std::int8_t, 15>;
using I16 = bytespool::Field<std::int16_t, 16>;
using I32 = bytespool::Field<std::int32_t, 18>;
using I64 = bytespool::Field<std::int64_t, 22>;
using AllIntegerFields = bytespool::Layout<U8, U16, U32, U64, I8, I16, I32, I64>;

using Text = bytespool::CharField<0, 8>;
using NullPaddedText = bytespool::CharField<0, 5, '\0'>;
using TextLayout = bytespool::Layout<Text>;
using NullPaddedLayout = bytespool::Layout<NullPaddedText>;

using IntegerView = bytespool::MessageView<AllIntegerFields>;
using ForeignField = bytespool::Field<std::uint8_t, 31>;

template <typename TView, typename TField>
concept CanReadField = requires(const TView& aView) {
    aView.template get<TField>();
};

static_assert(AllIntegerFields::MinSize == 30);
static_assert(bytespool::FieldOf<U8, AllIntegerFields>);
static_assert(!bytespool::FieldOf<ForeignField, AllIntegerFields>);
static_assert(CanReadField<IntegerView, U8>);
static_assert(!CanReadField<IntegerView, ForeignField>);

}  // namespace

TEST(MessageView, RejectsDataShorterThanLayout) {
    const std::array data{byte(0x01), byte(0x02)};

    const auto view = bytespool::MessageView<bytespool::Layout<U8, U16>>::create(data);

    ASSERT_FALSE(view.has_value());
    EXPECT_EQ(view.error(), bytespool::ErrorCode::MessageTooShort);
}

TEST(MessageView, AcceptsExactSizeAndLargerMessages) {
    const std::array exact{byte(0x7A), byte(0x00), byte(0x00)};
    const std::array larger{byte(0x7A), byte(0x00), byte(0x00), byte(0xFF)};

    const auto exactView = bytespool::MessageView<bytespool::Layout<U8, U16>>::create(exact);
    const auto largerView = bytespool::MessageView<bytespool::Layout<U8, U16>>::create(larger);

    ASSERT_TRUE(exactView.has_value());
    ASSERT_TRUE(largerView.has_value());
    EXPECT_EQ(exactView->get<U8>(), 0x7AU);
    EXPECT_EQ(largerView->get<U8>(), 0x7AU);
    EXPECT_EQ(largerView->bytes().size(), larger.size());
}

TEST(MessageView, ReadsAllFixedWidthIntegerTypesFromUnalignedData) {
    // The view begins one byte into the array to prove decoding does not rely
    // on the input pointer's alignment.
    const std::array storage{
        byte(0xEE),
        byte(0xFE),                                           // uint8
        byte(0x12), byte(0x34),                               // uint16
        byte(0x89), byte(0xAB), byte(0xCD), byte(0xEF),       // uint32
        byte(0x01), byte(0x23), byte(0x45), byte(0x67),
        byte(0x89), byte(0xAB), byte(0xCD), byte(0xEF),       // uint64
        byte(0x80),                                           // int8 min
        byte(0x80), byte(0x00),                               // int16 min
        byte(0x80), byte(0x00), byte(0x00), byte(0x00),       // int32 min
        byte(0x80), byte(0x00), byte(0x00), byte(0x00),
        byte(0x00), byte(0x00), byte(0x00), byte(0x00)};      // int64 min

    const bytespool::Bytes unaligned{storage.data() + 1, storage.size() - 1};
    const auto view = bytespool::MessageView<AllIntegerFields>::create(unaligned);

    ASSERT_TRUE(view.has_value());
    EXPECT_EQ(view->get<U8>(), 0xFEU);
    EXPECT_EQ(view->get<U16>(), 0x1234U);
    EXPECT_EQ(view->get<U32>(), 0x89ABCDEFU);
    EXPECT_EQ(view->get<U64>(), 0x0123456789ABCDEFULL);
    EXPECT_EQ(view->get<I8>(), std::numeric_limits<std::int8_t>::min());
    EXPECT_EQ(view->get<I16>(), std::numeric_limits<std::int16_t>::min());
    EXPECT_EQ(view->get<I32>(), std::numeric_limits<std::int32_t>::min());
    EXPECT_EQ(view->get<I64>(), std::numeric_limits<std::int64_t>::min());
}

TEST(MessageView, TrimsOnlyTrailingPadding) {
    const std::array data{
        byte(' '), byte('A'), byte(' '), byte('B'),
        byte(' '), byte(' '), byte(' '), byte(' ')};
    const auto view = bytespool::MessageView<TextLayout>::create(data);

    ASSERT_TRUE(view.has_value());
    EXPECT_EQ(view->get<Text>(), " A B");
}

TEST(MessageView, AllPaddingProducesAnEmptyViewIntoOriginalStorage) {
    const std::array data{
        byte(0x00), byte(0x00), byte(0x00), byte(0x00), byte(0x00)};
    const auto view = bytespool::MessageView<NullPaddedLayout>::create(data);

    ASSERT_TRUE(view.has_value());
    const std::string_view value = view->get<NullPaddedText>();
    EXPECT_TRUE(value.empty());
    EXPECT_EQ(value.data(), reinterpret_cast<const char*>(data.data()));
}

TEST(MessageView, CharFieldReturnsAViewIntoOriginalStorage) {
    const std::array data{
        byte('X'), byte('Y'), byte('Z'), byte(' '),
        byte(' '), byte(' '), byte(' '), byte(' ')};
    const auto view = bytespool::MessageView<TextLayout>::create(data);

    ASSERT_TRUE(view.has_value());
    const std::string_view value = view->get<Text>();
    EXPECT_EQ(value, "XYZ");
    EXPECT_EQ(value.data(), reinterpret_cast<const char*>(data.data()));
}
