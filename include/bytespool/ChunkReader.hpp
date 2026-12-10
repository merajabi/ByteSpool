/**
 * @file ChunkReader.hpp
 * @brief I/O chunking layer filling a StreamBuffer from a ByteSource.
 */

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

/// Status of a chunk-read operation from the underlying source.
enum class ChunkStatus { DataAvailable, EndOfInput, SourceFailed, LimitExceeded };

/// Result structure for chunk read operations.
struct ChunkResult {
    ChunkStatus myStatus;                      ///< Outcome of the read.
    std::optional<SourceError> mySourceError;  ///< System error if myStatus is SourceFailed.
};

/**
 * @brief Fills a StreamBuffer from a ByteSource, processing one chunk per call.
 * 
 * Manages buffer memory reservation, source reading, and commit logic.
 *
 * @tparam TSource The ByteSource type (must satisfy ByteSource concept).
 */
template <ByteSource TSource>
class ChunkReader {
public:
    /**
     * @brief Constructs a reader for a specific source.
     * 
     * @param[in] aSource The byte source to read from.
     * @param[in] aChunkSize Target size for each read chunk.
     */
    ChunkReader(TSource aSource, std::size_t aChunkSize)
        : mySource(std::move(aSource)), myChunkSize(aChunkSize) {}

    /**
     * @brief Reads one chunk of data into the provided buffer.
     * 
     * Handles buffer preparation, reading, validation, and committing data.
     * 
     * @param[in,out] aBuffer The target buffer to fill.
     * @return ChunkResult indicating success or failure status.
     */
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
    TSource mySource;        ///< Input source.
    std::size_t myChunkSize; ///< Requested chunk size.
};

}  // namespace bytespool::detail
