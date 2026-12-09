/**
 * @file SourceTest.cpp
 * @brief Unit tests for SpanSource and FileSource read/EOF/error behaviour.
 */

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

/**
 * @brief Converts an integer literal to std::byte for test fixtures.
 * @param[in] aValue Byte value in the 0..255 range.
 * @return Corresponding std::byte.
 */
std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

/**
 * @brief RAII temporary binary file used to exercise FileSource.
 *
 * @details Writes the supplied contents to a uniquely named file under the
 *          system temp directory and removes it on destruction. Uniqueness comes
 *          from a steady-clock timestamp plus an atomic counter, so parallel
 *          test processes do not collide.
 */
class TempFile {
public:
    /**
     * @brief Creates and populates the temporary file.
     * @param[in] aContents Bytes to write; may be empty to create a zero-length file.
     * @throws std::runtime_error if the file cannot be created or written.
     */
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

    /// Removes the temporary file, ignoring errors during cleanup.
    ~TempFile() {
        std::error_code ignored;
        std::filesystem::remove(myPath, ignored);
    }

    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;

    /**
     * @brief Returns the path of the temporary file.
     * @return Reference to the stored path.
     */
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return myPath; }

private:
    std::filesystem::path myPath;  ///< Location of the temporary file.
};

}  // namespace

/**
 * @test
 * @brief SpanSource returns all bytes once, then a stable zero-length read.
 *
 * @details Arrange: a 3-byte span and a 4-byte output buffer. Act: read three
 *          times. Assert: 3 bytes copied in order, then 0 and 0.
 *
 * @par Why this matters
 * Zero-at-EOF is the reader's end-of-input signal. A source that returned an
 * error there, or kept returning data, would hang or truncate the pipeline.
 */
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

/**
 * @test
 * @brief The configured maximum read size caps each read even when more space
 *        and more data are available.
 *
 * @details Arrange: 5 input bytes, max read size 2, 8-byte output. Act: read
 *          until exhaustion. Assert: 2, 2, 1, 0.
 *
 * @par Why this matters
 * Short reads exercise the reader's partial-chunk handling; the cap is what
 * makes that path reachable in tests and on real streams.
 */
TEST(SpanSource, RespectsMaximumReadSize) {
    const std::array input{byte(1), byte(2), byte(3), byte(4), byte(5)};
    bytespool::SpanSource source(input, 2);
    std::array<std::byte, 8> output{};

    EXPECT_EQ(source.read(output), std::size_t{2});
    EXPECT_EQ(source.read(output), std::size_t{2});
    EXPECT_EQ(source.read(output), std::size_t{1});
    EXPECT_EQ(source.read(output), std::size_t{0});
}

/**
 * @test
 * @brief An empty output span is reported as InvalidReadSize, not a zero read.
 *
 * @details Arrange: a one-byte span source. Act: read into an empty span.
 *          Assert: error with InvalidReadSize.
 *
 * @par Why this matters
 * Distinguishes "no space given" from "no data left"; collapsing the two would
 * make the reader treat a caller bug as EOF and silently stop.
 */
TEST(SpanSource, RejectsAnEmptyOutputSpan) {
    const std::array input{byte(1)};
    bytespool::SpanSource source(input);

    const auto result = source.read({});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().myCode, bytespool::SourceErrorCode::InvalidReadSize);
}

/**
 * @test
 * @brief A zero maximum read size is rejected at construction.
 *
 * @details Arrange: none. Act: construct SpanSource with max read size 0.
 *          Assert: std::invalid_argument.
 *
 * @par Why this matters
 * A zero cap would make every read return 0, which the reader interprets as
 * EOF; failing loudly at construction prevents a confusing silent no-op.
 */
TEST(SpanSource, RejectsAZeroMaximumReadSize) {
    const std::array input{byte(1)};
    EXPECT_THROW((bytespool::SpanSource{input, 0}), std::invalid_argument);
}

/**
 * @test
 * @brief FileSource streams a binary file in chunks and then reports EOF.
 *
 * @details Arrange: a file containing 0x00 0x80 0xFF 0x0A, 2-byte output.
 *          Act: read until exhaustion. Assert: two full reads with the exact
 *          bytes, then 0 and 0.
 *
 * @par Why this matters
 * Binary mode must not translate bytes; 0x0A would become 0x0D 0x0A in text
 * mode and corrupt every payload containing a newline byte.
 */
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

/**
 * @test
 * @brief An empty file yields EOF on the first read.
 *
 * @details Arrange: a zero-length temp file. Act: one read. Assert: 0 bytes.
 *
 * @par Why this matters
 * Empty inputs must terminate the pipeline cleanly rather than being reported
 * as a truncated frame.
 */
TEST(FileSource, ReadsAnEmptyFileAsImmediateEof) {
    const TempFile file({});
    auto opened = bytespool::FileSource::open(file.path());
    ASSERT_TRUE(opened.has_value());

    std::array<std::byte, 1> output{};
    EXPECT_EQ(opened->read(output), std::size_t{0});
}

/**
 * @test
 * @brief Opening a missing file reports OpenFailed.
 *
 * @details Arrange: a path that is removed before use. Act: open. Assert: no
 *          value, error OpenFailed.
 *
 * @par Why this matters
 * Distinguishes open-time failure from read-time failure so callers can report
 * the correct diagnostic and avoid starting a run that cannot succeed.
 */
TEST(FileSource, ReportsOpenFailure) {
    const auto path = std::filesystem::temp_directory_path() /
                      "bytespool_missing_source_test_file.bin";
    std::error_code ignored;
    std::filesystem::remove(path, ignored);

    const auto opened = bytespool::FileSource::open(path);
    ASSERT_FALSE(opened.has_value());
    EXPECT_EQ(opened.error().myCode, bytespool::SourceErrorCode::OpenFailed);
}

/**
 * @test
 * @brief An empty output span on a FileSource is InvalidReadSize.
 *
 * @details Arrange: an opened empty temp file. Act: read into an empty span.
 *          Assert: error with InvalidReadSize.
 *
 * @par Why this matters
 * Keeps the empty-span contract identical across sources so the reader needs no
 * source-specific special cases.
 */
TEST(FileSource, RejectsAnEmptyOutputSpan) {
    const TempFile file({});
    auto opened = bytespool::FileSource::open(file.path());
    ASSERT_TRUE(opened.has_value());

    const auto result = opened->read({});
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().myCode, bytespool::SourceErrorCode::InvalidReadSize);
}

/**
 * @test
 * @brief Reading a directory surfaces ReadFailed where the platform allows the
 *        directory to be opened as a stream.
 *
 * @details Arrange: open the temp directory itself. Act: read from it. Assert:
 *          ReadFailed, or skip when the platform refuses the directory open or
 *          the standard library does not report a failure.
 *
 * @par Why this matters
 * This is the only reliable way to force a genuine stream read error, which
 * validates the ReadFailed mapping rather than just the happy path. The skips
 * are deliberate: iostream behaviour for directories is not portable.
 */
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
