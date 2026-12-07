#pragma once

#include "Source.hpp"

#include <cerrno>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <limits>
#include <utility>

namespace bytespool {

// Sequential binary file source. File access failures are reported as values,
// keeping the ByteSource contract non-throwing for read operations.
class FileSource {
public:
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

    [[nodiscard]] ReadResult read(MutableBytes aOutput) noexcept {
        if (aOutput.empty()) {
            return std::unexpected(
                SourceError{SourceErrorCode::InvalidReadSize, 0});
        }

        // badbit takes precedence over eofbit: a low-level I/O failure must
        // never be mistaken for a clean end of file.
        if (myStream.bad()) {
            return std::unexpected(
                SourceError{SourceErrorCode::ReadFailed, 0});
        }
        if (myStream.eof()) {
            return std::size_t{0};
        }
        if (myStream.fail()) {
            return std::unexpected(
                SourceError{SourceErrorCode::ReadFailed, 0});
        }

        const std::streamsize maxStreamSize =
            std::numeric_limits<std::streamsize>::max();
        const std::streamsize requestSize =
            std::cmp_greater(aOutput.size(), maxStreamSize)
                ? maxStreamSize
                : static_cast<std::streamsize>(aOutput.size());

        errno = 0;
        try {
            myStream.read(reinterpret_cast<char*>(aOutput.data()), requestSize);
        } catch (...) {
            return std::unexpected(
                SourceError{SourceErrorCode::ReadFailed, errno});
        }

        if (myStream.bad()) {
            return std::unexpected(
                SourceError{SourceErrorCode::ReadFailed, errno});
        }

        const std::streamsize bytesRead = myStream.gcount();
        if (bytesRead > 0) {
            return static_cast<std::size_t>(bytesRead);
        }

        if (myStream.eof()) {
            return std::size_t{0};
        }

        if (myStream.fail()) {
            return std::unexpected(
                SourceError{SourceErrorCode::ReadFailed, errno});
        }

        return std::unexpected(
            SourceError{SourceErrorCode::ReadFailed, errno});
    }

private:
    explicit FileSource(std::ifstream aStream) : myStream(std::move(aStream)) {}

    std::ifstream myStream;
};

static_assert(ByteSource<FileSource>);

}  // namespace bytespool
