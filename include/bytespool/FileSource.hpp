/**
 * @file FileSource.hpp
 * @brief File-based sequential byte source.
 */

#pragma once

#include "Source.hpp"

#include <cerrno>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <limits>
#include <utility>

namespace bytespool {

/**
 * @brief Sequential binary file source.
 * @details Operations never throw and report I/O errors as values.
 * @note Error reporting using errno is best-effort: iostreams do not reliably set errno;
 *       the value may be 0 or stale even on actual failure.
 */
class FileSource {
public:
    /**
     * @brief Opens a file for binary reading.
     * @param[in] aPath Path to the input file.
     * @return Expected FileSource on success, or SourceError (OpenFailed) with system context.
     */
    [[nodiscard]] static std::expected<FileSource, SourceError>
    open(const std::filesystem::path& aPath) {
        errno = 0;
        std::ifstream stream(aPath, std::ios::binary);
        if (!stream.is_open()) {
            return std::unexpected(
                SourceError{SourceErrorCode::OpenFailed, errno});
        }
        return FileSource{std::move(stream)};
    }

    /**
     * @brief Reads data from the file stream.
     * @param[in,out] aOutput Buffer to populate.
     * @return Bytes read, or SourceError on I/O failure.
     */
    [[nodiscard]] ReadResult read(MutableBytes aOutput) noexcept {
        if (aOutput.empty()) {
            return std::unexpected(
                SourceError{SourceErrorCode::InvalidReadSize, 0});
        }
        if (myStream.bad() || (myStream.fail() && !myStream.eof())) {
            return readFailure();
        }
        if (myStream.eof()) {
            return std::size_t{0};
        }

        const auto maximum = std::numeric_limits<std::streamsize>::max();
        const std::streamsize requestSize =
            std::cmp_greater(aOutput.size(), maximum)
                ? maximum
                : static_cast<std::streamsize>(aOutput.size());

        errno = 0;
        myStream.read(reinterpret_cast<char*>(aOutput.data()), requestSize);
        const std::streamsize bytesRead = myStream.gcount();

        if (myStream.bad()) {
            return readFailure();
        }
        if (bytesRead > 0) {
            return static_cast<std::size_t>(bytesRead);
        }
        if (myStream.eof()) {
            return std::size_t{0};
        }
        return readFailure();
    }

private:
    /**
     * @brief Private constructor.
     * @param[in] aStream Opened ifstream.
     */
    explicit FileSource(std::ifstream aStream) : myStream(std::move(aStream)) {}

    /**
     * @brief Constructs read failure error from errno.
     * @return SourceError with ReadFailed code.
     */
    [[nodiscard]] static ReadResult readFailure() noexcept {
        return std::unexpected(SourceError{SourceErrorCode::ReadFailed, errno});
    }

    std::ifstream myStream; ///< Underlying file stream.
};

/// Verify FileSource satisfies the ByteSource concept.
static_assert(ByteSource<FileSource>);

}  // namespace bytespool
