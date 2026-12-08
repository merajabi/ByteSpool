#include <bit>
#include <cstdint>
#include <expected>

#include <gtest/gtest.h>

TEST(Smoke, Cpp23LibraryFeaturesAreAvailable) {
    const std::expected<int, int> value{42};
    EXPECT_TRUE(value.has_value());
    EXPECT_EQ(value.value(), 42);
    EXPECT_EQ(std::byteswap(std::uint16_t{0x0102}), std::uint16_t{0x0201});
}
