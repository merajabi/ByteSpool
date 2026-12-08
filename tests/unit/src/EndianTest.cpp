#include <bytespool/Endian.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

#include <gtest/gtest.h>

namespace {
std::byte byte(unsigned int aValue) { return static_cast<std::byte>(aValue); }
}  // namespace

TEST(Endian, LoadsUnsignedIntegersInBigEndianOrder) {
    const std::array data{byte(0x12), byte(0x34), byte(0x56), byte(0x78)};
    EXPECT_EQ(bytespool::detail::ByteOrderTraits<bytespool::BigEndian>::load<std::uint16_t>(data),
              0x1234U);
    EXPECT_EQ(bytespool::detail::ByteOrderTraits<bytespool::BigEndian>::load<std::uint32_t>(data),
              0x12345678U);
}

TEST(Endian, LoadsSignedIntegerBitPatterns) {
    const std::array negative{byte(0xFF), byte(0xFF), byte(0xFF), byte(0xFE)};
    EXPECT_EQ(bytespool::detail::ByteOrderTraits<bytespool::BigEndian>::load<std::int32_t>(negative),
              -2);
}

TEST(Endian, SupportsUnalignedInput) {
    const std::array storage{byte(0x00), byte(0x01), byte(0x02), byte(0x03)};
    const bytespool::Bytes unaligned{storage.data() + 1, 2};
    EXPECT_EQ(bytespool::detail::ByteOrderTraits<bytespool::BigEndian>::load<std::uint16_t>(unaligned),
              0x0102U);
}
