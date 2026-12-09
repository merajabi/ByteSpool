/**
 * @file SmokeTest.cpp
 * @brief Minimal end-to-end smoke test across the framing pipeline.
 */

#include <bit>
#include <cstdint>
#include <expected>

#include <gtest/gtest.h>

/**
 * @test
 * @brief The toolchain and standard library provide the C++23 facilities the library uses.
 *
 * @details Arrange: none. Act: construct a std::expected holding 42 and byteswap
 *          a little-endian uint16_t. Assert: has_value, value 42, and the
 *          swapped value 0x0201.
 *
 * @par Why this matters
 * Compile-time precondition for the build: <expected>, <bit>, and the
 * std::byte/<cstdint> traits every header depends on. A failing compiler
 * configuration fails here with one obvious cause instead of a cascade of
 * template errors in headers.
 */
TEST(Smoke, Cpp23LibraryFeaturesAreAvailable) {
    const std::expected<int, int> value{42};
    EXPECT_TRUE(value.has_value());
    EXPECT_EQ(value.value(), 42);
    EXPECT_EQ(std::byteswap(std::uint16_t{0x0102}), std::uint16_t{0x0201});
}
