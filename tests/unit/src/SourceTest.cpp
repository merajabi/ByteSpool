#include <bytespool/FileSource.hpp>
#include <bytespool/SpanSource.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

namespace {

std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

class TempFile {
public:
    explicit TempFile(const std::vector<std::byte>& aContents) {
        static std::atomic_uint64_t nextId{0};
        const auto timestamp = std::chrono::steady_clock::now().time_since_epoch().count();
        myPath = std::filesystem::temp_directory_path() /
            ("bytespool_" + std::to_string(timestamp) + "_" +
             std::to_string(nextId.fetch_add(1)) + ".bin");

        std::ofstream output(myPath, std::ios::binary);
        if (!output) {
            throw std::runtime_error("failed to create temporary test file");
        }
        if (!aContents.empty()) {
            output.write(reinterpret_cast<const char*>(aContents.data()),
                         static_cast<std::streamsize>(aContents.size()));
        }
        if (!output) {
            throw std::runtime_error("failed to write temporary test file");
        }
    }

    ~TempFile() {
        std::error_code ignored;
        std::filesystem::remove(myPath, ignored);
    }

    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return myPath; }

private:
    std::filesystem::path myPath;
};

}  // namespace

TEST(SpanSource, ReadsAllDataThenReturnsStableEof) {
    const std::array input{byte(1), byte(2), byte(3)};
    bytespool::SpanSource source(input);
    std::array<std::byte, 4> output{};

    const auto first = source.read(output);
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(*first, 3U);
    EXPECT_EQ(output[0], byte(1));
    EXPECT_EQ(output[2], byte(3));

    EXPECT_EQ(source.read(output), std::size_t{0});
    EXPECT_EQ(source.read(output), std::size_t{0});
}

TEST(SpanSource, RespectsMaximumReadSize) {
    const std::array input{byte(1), byte(2), byte(3), byte(4), byte(5)};
    bytespool::SpanSource source(input, 2);
    std::array<std::byte, 8> output{};

    EXPECT_EQ(source.read(output), std::size_t{2});
    EXPECT_EQ(source.read(output), std::size_t{2});
    EXPECT_EQ(source.read(output), std::size_t{1});
    EXPECT_EQ(source.read(output), std::size_t{0});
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

TEST(FileSource, ReadsBinaryFileThenReturnsStableEof) {
    const std::vector<std::byte> input{byte(0), byte(0x80), byte(0xFF), byte(0x0A)};
    const TempFile file(input);

    auto opened = bytespool::FileSource::open(file.path());
    ASSERT_TRUE(opened.has_value());

    std::array<std::byte, 2> output{};
    EXPECT_EQ(opened->read(output), std::size_t{2});
    EXPECT_EQ(output[0], byte(0));
    EXPECT_EQ(output[1], byte(0x80));

    EXPECT_EQ(opened->read(output), std::size_t{2});
    EXPECT_EQ(output[0], byte(0xFF));
    EXPECT_EQ(output[1], byte(0x0A));
    EXPECT_EQ(opened->read(output), std::size_t{0});
    EXPECT_EQ(opened->read(output), std::size_t{0});
}

TEST(FileSource, ReadsAnEmptyFileAsImmediateEof) {
    const TempFile file({});
    auto opened = bytespool::FileSource::open(file.path());
    ASSERT_TRUE(opened.has_value());

    std::array<std::byte, 1> output{};
    EXPECT_EQ(opened->read(output), std::size_t{0});
}

TEST(FileSource, ReportsOpenFailure) {
    const auto path = std::filesystem::temp_directory_path() /
                      "bytespool_missing_source_test_file.bin";
    std::error_code ignored;
    std::filesystem::remove(path, ignored);

    const auto opened = bytespool::FileSource::open(path);
    ASSERT_FALSE(opened.has_value());
    EXPECT_EQ(opened.error().myCode, bytespool::SourceErrorCode::OpenFailed);
}

TEST(FileSource, RejectsAnEmptyOutputSpan) {
    const TempFile file({});
    auto opened = bytespool::FileSource::open(file.path());
    ASSERT_TRUE(opened.has_value());

    const auto result = opened->read({});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().myCode, bytespool::SourceErrorCode::InvalidReadSize);
}

TEST(FileSource, ReportsReadFailureForADirectoryWhenSupported) {
    const auto directory = std::filesystem::temp_directory_path();
    auto opened = bytespool::FileSource::open(directory);
    if (!opened) {
        GTEST_SKIP() << "This platform does not allow opening a directory as a stream";
    }

    std::array<std::byte, 32> output{};
    const auto result = opened->read(output);
    if (result) {
        GTEST_SKIP() << "The standard library did not expose a directory read failure";
    }
    EXPECT_EQ(result.error().myCode, bytespool::SourceErrorCode::ReadFailed);
}
