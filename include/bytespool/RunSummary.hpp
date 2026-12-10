/**
 * @file RunSummary.hpp
 * @brief Diagnostic summary of a StreamReader processing run.
 */

#pragma once

#include "Error.hpp"
#include "Source.hpp"

#include <array>
#include <cstddef>
#include <exception>
#include <optional>

namespace bytespool {

/**
 * @brief The terminal status of a streaming processing run.
 */
enum class RunStatus {
    CompletedEof,               ///< Successfully reached end of stream.
    CompletedWithTrailingBytes, ///< EOF with unconsumed bytes in buffer.
    StoppedByFramingError,      ///< Terminated due to a framing error.
    StoppedByUser,              ///< Terminated by user callback request (Stop).
    SourceFailed,               ///< Terminated due to source error.
    LimitExceeded,              ///< Terminated due to buffer limit or allocation failure.
    CallbackFailed              ///< Terminated due to user callback exception.
};

/**
 * @brief Aggregate diagnostic summary of a processing run.
 *
 * @details Produced by detail::RunRecorder::finish and returned from
 *          StreamReader::run. myErrorsByCode is indexed by the underlying
 *          value of ErrorCode (ErrorCodeCount buckets), so the distribution
 *          aligns with the ErrorCode enum order.
 */
struct RunSummary {
    RunStatus myStatus{RunStatus::CompletedEof}; ///< Final run status.
    std::size_t myFrames{0};                     ///< Total number of frames successfully processed.
    std::size_t myBytesConsumed{0};              ///< Total bytes consumed by all processed frames.
    std::size_t myTrailingBytes{0};              ///< Bytes remaining in buffer at end of run.
    std::size_t myErrors{0};                     ///< Total count of framing/system errors encountered.
    std::array<std::size_t, ErrorCodeCount> myErrorsByCode{}; ///< Error distribution by code.
    std::optional<SourceError> mySourceError;    ///< Captured I/O source error, if any.
    std::exception_ptr myCallbackException;      ///< Exception from user callback, if any.
    std::size_t myPeakBufferCapacity{0};         ///< Maximum buffer size observed during run.
};

}  // namespace bytespool
