#pragma once

#include "Source.hpp"

#include <cerrno>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <limits>
#include <utility>

namespace bytespool {

// Sequential binary file source. read() never throws and reports I/O errors as values.
// SourceError::mySystemError carries errno, which is best-effort: iostreams do not
// reliably set it, so the value may be 0 or stale even on a real failure.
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
    explicit FileSource(std::ifstream aStream) : myStream(std::move(aStream)) {}

    [[nodiscard]] static ReadResult readFailure() noexcept {
        return std::unexpected(SourceError{SourceErrorCode::ReadFailed, errno});
    }

    std::ifstream myStream;
};

static_assert(ByteSource<FileSource>);

}  // namespace bytespool
