#include <bytespool.hpp>

#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace {

std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

std::filesystem::path temporaryPath(const char* aName) {
    return std::filesystem::temp_directory_path() / aName;
}

}  // namespace

TEST(SpanSource, ReadsAllDataAndThenReturnsEof) {
    const std::array input{byte(1), byte(2), byte(3)};
    bytespool::SpanSource source(input);
    std::array<std::byte, 4> output{};

    const auto first = source.read(output);
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(*first, 3U);
    EXPECT_EQ(output[0], byte(1));
    EXPECT_EQ(output[2], byte(3));

    const auto eof = source.read(output);
    ASSERT_TRUE(eof.has_value());
    EXPECT_EQ(*eof, 0U);
}

TEST(SpanSource, RespectsMaximumReadSize) {
    const std::array input{byte(1), byte(2), byte(3), byte(4), byte(5)};
    bytespool::SpanSource source(input, 2);
    std::array<std::byte, 8> output{};

    const auto first = source.read(output);
    const auto second = source.read(output);
    const auto third = source.read(output);

    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(second.has_value());
    ASSERT_TRUE(third.has_value());
    EXPECT_EQ(*first, 2U);
    EXPECT_EQ(*second, 2U);
    EXPECT_EQ(*third, 1U);
}

TEST(SpanSource, RejectsAnEmptyOutputSpan) {
    const std::array input{byte(1)};
    bytespool::SpanSource source(input);

    const auto result = source.read({});

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().myCode, bytespool::SourceErrorCode::InvalidReadSize);
}

TEST(SpanSource, RejectsAZeroMaximumReadSize) {
    const std::array input{byte(1)};

    EXPECT_THROW((bytespool::SpanSource{input, 0}), std::invalid_argument);
}

TEST(FileSource, ReadsBinaryFileAndReportsEof) {
    const auto path = temporaryPath("bytespool_source_test.bin");
    const std::array input{byte(0), byte(0x80), byte(0xFF), byte(0x0A)};
    {
        std::ofstream output(path, std::ios::binary);
        ASSERT_TRUE(output.is_open());
        output.write(reinterpret_cast<const char*>(input.data()),
                     static_cast<std::streamsize>(input.size()));
        ASSERT_TRUE(output.good());
    }

    auto opened = bytespool::FileSource::open(path);
    ASSERT_TRUE(opened.has_value());

    std::array<std::byte, 2> output{};
    const auto first = opened->read(output);
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(*first, 2U);
    EXPECT_EQ(output[0], byte(0));
    EXPECT_EQ(output[1], byte(0x80));

    const auto second = opened->read(output);
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(*second, 2U);
    EXPECT_EQ(output[0], byte(0xFF));
    EXPECT_EQ(output[1], byte(0x0A));

    const auto eof = opened->read(output);
    ASSERT_TRUE(eof.has_value());
    EXPECT_EQ(*eof, 0U);

    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}

TEST(FileSource, ReportsOpenFailure) {
    const auto path = temporaryPath("bytespool_file_that_does_not_exist.bin");
    std::error_code ignored;
    std::filesystem::remove(path, ignored);

    const auto opened = bytespool::FileSource::open(path);

    ASSERT_FALSE(opened.has_value());
    EXPECT_EQ(opened.error().myCode, bytespool::SourceErrorCode::OpenFailed);
}

TEST(FileSource, RejectsAnEmptyOutputSpan) {
    const auto path = temporaryPath("bytespool_empty_output_test.bin");
    {
        std::ofstream output(path, std::ios::binary);
        ASSERT_TRUE(output.is_open());
    }

    auto opened = bytespool::FileSource::open(path);
    ASSERT_TRUE(opened.has_value());
    const auto result = opened->read({});

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().myCode, bytespool::SourceErrorCode::InvalidReadSize);

    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}
