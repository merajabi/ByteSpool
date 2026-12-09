#pragma once

#include "Error.hpp"
#include "Source.hpp"
#include "StreamBuffer.hpp"
#include "Types.hpp"

#include <cstddef>
#include <expected>
#include <new>
#include <optional>
#include <utility>

namespace bytespool::detail {

enum class ChunkStatus { DataAvailable, EndOfInput, SourceFailed, LimitExceeded };

struct ChunkResult {
    ChunkStatus myStatus;
    std::optional<SourceError> mySourceError;  // set only for SourceFailed
};

/// Fills a StreamBuffer from a ByteSource, one chunk per call.
template <ByteSource TSource>
class ChunkReader {
public:
    ChunkReader(TSource aSource, std::size_t aChunkSize)
        : mySource(std::move(aSource)), myChunkSize(aChunkSize) {}

    [[nodiscard]] ChunkResult readInto(StreamBuffer& aBuffer) {
        std::expected<MutableBytes, ErrorCode> reservation =
            std::unexpected(ErrorCode::LimitExceeded);
        try {
            reservation = aBuffer.prepareWrite(myChunkSize);
        } catch (const std::bad_alloc&) {
            return {ChunkStatus::LimitExceeded, std::nullopt};
        }
        if (!reservation) {
            return {ChunkStatus::LimitExceeded, std::nullopt};
        }

        const MutableBytes target = reservation->first(myChunkSize);
        const ReadResult result = mySource.read(target);
        if (!result) {
            aBuffer.cancelWrite();
            return {ChunkStatus::SourceFailed, result.error()};
        }

        const std::size_t bytesRead = *result;
        if (bytesRead > target.size()) {
            aBuffer.cancelWrite();
            return {ChunkStatus::SourceFailed,
                    SourceError{SourceErrorCode::InvalidReadSize, 0}};
        }

        aBuffer.commit(bytesRead);
        return {bytesRead == 0 ? ChunkStatus::EndOfInput : ChunkStatus::DataAvailable,
                std::nullopt};
    }

private:
    TSource mySource;
    std::size_t myChunkSize;
};

}  // namespace bytespool::detail
