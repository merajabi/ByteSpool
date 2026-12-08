#include <bytespool/Endian.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

#include <gtest/gtest.h>

namespace {

using bytespool::Bytes;

std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

}  // namespace

TEST(Endian, LoadsUnsignedIntegersInBigEndianOrder) {
    const std::array data{
        byte(0x12), byte(0x34), byte(0x56), byte(0x78),
        byte(0x01), byte(0x23), byte(0x45), byte(0x67),
        byte(0x89), byte(0xAB), byte(0xCD), byte(0xEF)};

    EXPECT_EQ(bytespool::detail::loadBigEndian<std::uint8_t>(Bytes{data}.subspan(0, 1)), 0x12U);
    EXPECT_EQ(bytespool::detail::loadBigEndian<std::uint16_t>(Bytes{data}.subspan(0, 2)), 0x1234U);
    EXPECT_EQ(bytespool::detail::loadBigEndian<std::uint32_t>(Bytes{data}.subspan(0, 4)), 0x12345678U);
    EXPECT_EQ(bytespool::detail::loadBigEndian<std::uint64_t>(Bytes{data}.subspan(4, 8)),
              0x0123456789ABCDEFULL);
}

TEST(Endian, LoadsSignedExtremaWithoutSignExtensionErrors) {
    const std::array minimum8{byte(0x80)};
    const std::array minimum16{byte(0x80), byte(0x00)};
    const std::array minimum32{byte(0x80), byte(0x00), byte(0x00), byte(0x00)};
    const std::array minimum64{
        byte(0x80), byte(0x00), byte(0x00), byte(0x00),
        byte(0x00), byte(0x00), byte(0x00), byte(0x00)};
    const std::array maximum8{byte(0x7F)};
    const std::array maximum16{byte(0x7F), byte(0xFF)};
    const std::array maximum32{byte(0x7F), byte(0xFF), byte(0xFF), byte(0xFF)};
    const std::array maximum64{
        byte(0x7F), byte(0xFF), byte(0xFF), byte(0xFF),
        byte(0xFF), byte(0xFF), byte(0xFF), byte(0xFF)};

    EXPECT_EQ(bytespool::detail::loadBigEndian<std::int8_t>(minimum8),
              std::numeric_limits<std::int8_t>::min());
    EXPECT_EQ(bytespool::detail::loadBigEndian<std::int16_t>(minimum16),
              std::numeric_limits<std::int16_t>::min());
    EXPECT_EQ(bytespool::detail::loadBigEndian<std::int32_t>(minimum32),
              std::numeric_limits<std::int32_t>::min());
    EXPECT_EQ(bytespool::detail::loadBigEndian<std::int64_t>(minimum64),
              std::numeric_limits<std::int64_t>::min());

    EXPECT_EQ(bytespool::detail::loadBigEndian<std::int8_t>(maximum8),
              std::numeric_limits<std::int8_t>::max());
    EXPECT_EQ(bytespool::detail::loadBigEndian<std::int16_t>(maximum16),
              std::numeric_limits<std::int16_t>::max());
    EXPECT_EQ(bytespool::detail::loadBigEndian<std::int32_t>(maximum32),
              std::numeric_limits<std::int32_t>::max());
    EXPECT_EQ(bytespool::detail::loadBigEndian<std::int64_t>(maximum64),
              std::numeric_limits<std::int64_t>::max());
}

TEST(Endian, HandlesUnalignedInput) {
    const std::array data{byte(0xFF), byte(0x01), byte(0x23), byte(0x45), byte(0x67)};

    EXPECT_EQ(bytespool::detail::loadBigEndian<std::uint32_t>(Bytes{data}.subspan(1)),
              0x01234567U);
}
