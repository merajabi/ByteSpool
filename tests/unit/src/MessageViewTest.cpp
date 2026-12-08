#include <bytespool/MessageView.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include <gtest/gtest.h>

namespace {
std::byte byte(unsigned int aValue) { return static_cast<std::byte>(aValue); }
using TypeField = bytespool::Field<std::uint8_t, 0>;
using SharesField = bytespool::Field<std::uint32_t, 1>;
using SymbolField = bytespool::CharField<5, 6>;
using MessageLayout = bytespool::Layout<TypeField, SharesField, SymbolField>;
}  // namespace

TEST(MessageView, RejectsMessageShorterThanItsLayout) {
    const std::array data{byte(1), byte(0), byte(0), byte(0), byte(2)};
    const auto view = bytespool::MessageView<MessageLayout>::create(data);
    ASSERT_FALSE(view.has_value());
    EXPECT_EQ(view.error(), bytespool::ErrorCode::MessageTooShort);
}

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

TEST(MessageView, PreservesLeadingAndEmbeddedPadding) {
    using TextField = bytespool::CharField<2, 5>;
    using TextLayout = bytespool::Layout<TextField>;
    const std::array data{byte(0), byte(0), byte(' '), byte('A'), byte(' '), byte('B'), byte(' ')};
    const auto view = bytespool::MessageView<TextLayout>::create(data);
    ASSERT_TRUE(view.has_value());
    EXPECT_EQ(view->get<TextField>(), std::string_view{" A B"});
}
