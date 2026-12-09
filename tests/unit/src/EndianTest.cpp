/**
 * @file EndianTest.cpp
 * @brief Unit tests for big-endian load/swap behaviour in Endian.hpp.
 */

#include <bytespool/Endian.hpp>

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
std::byte byte(unsigned int aValue) { return static_cast<std::byte>(aValue); }
}  // namespace

/**
 * @test
 * @brief Big-endian loads produce the expected numeric value for unsigned types.
 *
 * @details Arrange: a four-byte buffer 0x12 0x34 0x56 0x78. Act: load it as
 *          uint16_t and as uint32_t. Assert: 0x1234 and 0x12345678.
 *
 * @par Why this matters
 * Wire formats are big-endian; a byte-order regression here silently corrupts
 * every length field and every numeric message field decoded later.
 */
TEST(Endian, LoadsUnsignedIntegersInBigEndianOrder) {
    const std::array data{byte(0x12), byte(0x34), byte(0x56), byte(0x78)};
    EXPECT_EQ(bytespool::detail::ByteOrderTraits<bytespool::BigEndian>::load<std::uint16_t>(data),
              0x1234U);
    EXPECT_EQ(bytespool::detail::ByteOrderTraits<bytespool::BigEndian>::load<std::uint32_t>(data),
              0x12345678U);
}

/**
 * @test
 * @brief Signed fields preserve their bit pattern through the load.
 *
 * @details Arrange: 0xFFFFFFFE. Act: load as int32_t. Assert: -2, proving the
 *          implementation bit-casts rather than value-converting.
 *
 * @par Why this matters
 * Signed fields must round-trip two's-complement patterns; a narrowing or
 * saturating conversion would silently change decoded payload values.
 */
TEST(Endian, LoadsSignedIntegerBitPatterns) {
    const std::array negative{byte(0xFF), byte(0xFF), byte(0xFF), byte(0xFE)};
    EXPECT_EQ(bytespool::detail::ByteOrderTraits<bytespool::BigEndian>::load<std::int32_t>(negative),
              -2);
}

/**
 * @test
 * @brief A field can be read from an unaligned sub-span.
 *
 * @details Arrange: a four-byte buffer, then a two-byte span starting at
 *          offset 1 (odd address). Act: load as uint16_t. Assert: 0x0102.
 *
 * @par Why this matters
 * Fields live at arbitrary offsets inside a frame. The load is memcpy-based,
 * so unaligned access must not fault or misread.
 */
TEST(Endian, SupportsUnalignedInput) {
    const std::array storage{byte(0x00), byte(0x01), byte(0x02), byte(0x03)};
    const bytespool::Bytes unaligned{storage.data() + 1, 2};
    EXPECT_EQ(bytespool::detail::ByteOrderTraits<bytespool::BigEndian>::load<std::uint16_t>(unaligned),
              0x0102U);
}
