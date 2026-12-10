/**
 * @file RunRecorder.hpp
 * @brief Diagnostic tracker for StreamReader runs.
 */

#pragma once

#include "Error.hpp"
#include "RunSummary.hpp"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <utility>

namespace bytespool::detail {

/// Where the reader currently is in the stream (next frame to deliver).
struct StreamPosition {
    std::size_t myByteOffset{0}; ///< Offset of the next frame.
    std::size_t myFrameIndex{0}; ///< Index of the next frame.
};

/**
 * @brief Diagnostic state tracker during a streaming processing run.
 */
class RunRecorder {
public:
    /**
     * @brief Records a successfully processed frame.
     * @param[in] aFrameLength The length of the processed frame.
     */
    void recordFrame(std::size_t aFrameLength) noexcept {
        ++mySummary.myFrames;
        mySummary.myBytesConsumed += aFrameLength;
    }

    /**
     * @brief Records an error encountered during parsing.
     * @details The code is bucketed into myErrorsByCode; a code outside the
     *          ErrorCode range is remapped to InvalidFramerResult so the
     *          histogram stays indexable.
     * @param[in] aCode The error code.
     */
    void recordError(ErrorCode aCode) noexcept {
        std::size_t index = static_cast<std::size_t>(aCode);
        if (index >= mySummary.myErrorsByCode.size()) {
            aCode = ErrorCode::InvalidFramerResult;
            index = static_cast<std::size_t>(aCode);
        }
        ++mySummary.myErrors;
        ++mySummary.myErrorsByCode[index];
    }

    /**
     * @brief Observes the buffer capacity to track the peak value.
     * @param[in] aCapacity Capacity observed after the latest read or growth.
     */
    void observeBufferCapacity(std::size_t aCapacity) noexcept {
        mySummary.myPeakBufferCapacity =
            std::max(mySummary.myPeakBufferCapacity, aCapacity);
    }

    /**
     * @brief Records a source error.
     * @param[in] aError The I/O failure reported by the byte source.
     */
    void setSourceError(SourceError aError) noexcept { mySummary.mySourceError = aError; }
    /**
     * @brief Records an exception from a user callback.
     * @param[in] aException Exception pointer captured by invokeGuarded.
     */
    void setCallbackException(std::exception_ptr aException) noexcept {
        mySummary.myCallbackException = std::move(aException);
    }
    /**
     * @brief Updates the final run status.
     * @param[in] aStatus Terminal status for the run.
     */
    void setStatus(RunStatus aStatus) noexcept { mySummary.myStatus = aStatus; }

    /**
     * @brief Returns current stream position.
     * @return Byte offset and index of the next frame to deliver.
     */
    [[nodiscard]] StreamPosition position() const noexcept {
        return {mySummary.myBytesConsumed, mySummary.myFrames};
    }

    /**
     * @brief Finalizes the run and returns the summary.
     * @details Records the trailing byte count and folds the final capacity
     *          observation into the peak, then moves the summary out.
     * @param[in] aTrailingBytes Bytes left unconsumed in the buffer at end of run.
     * @param[in] aBufferCapacity Buffer capacity at end of run.
     * @return The completed RunSummary. The recorder is left moved-from and
     *         must not be used again.
     */
    [[nodiscard]] RunSummary finish(std::size_t aTrailingBytes,
                                    std::size_t aBufferCapacity) && noexcept {
        mySummary.myTrailingBytes = aTrailingBytes;
        observeBufferCapacity(aBufferCapacity);
        return std::move(mySummary);
    }

private:
    RunSummary mySummary{}; ///< Current summary state.
};

}  // namespace bytespool::detail
