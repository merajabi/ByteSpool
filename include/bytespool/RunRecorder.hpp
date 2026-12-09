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
    std::size_t myByteOffset{0};
    std::size_t myFrameIndex{0};
};

class RunRecorder {
public:
    void recordFrame(std::size_t aFrameLength) noexcept {
        ++mySummary.myFrames;
        mySummary.myBytesConsumed += aFrameLength;
    }

    void recordError(ErrorCode aCode) noexcept {
        std::size_t index = static_cast<std::size_t>(aCode);
        if (index >= mySummary.myErrorsByCode.size()) {
            aCode = ErrorCode::InvalidFramerResult;
            index = static_cast<std::size_t>(aCode);
        }
        ++mySummary.myErrors;
        ++mySummary.myErrorsByCode[index];
    }

    void observeBufferCapacity(std::size_t aCapacity) noexcept {
        mySummary.myPeakBufferCapacity =
            std::max(mySummary.myPeakBufferCapacity, aCapacity);
    }

    void setSourceError(SourceError aError) noexcept { mySummary.mySourceError = aError; }
    void setCallbackException(std::exception_ptr aException) noexcept {
        mySummary.myCallbackException = std::move(aException);
    }
    void setStatus(RunStatus aStatus) noexcept { mySummary.myStatus = aStatus; }

    [[nodiscard]] StreamPosition position() const noexcept {
        return {mySummary.myBytesConsumed, mySummary.myFrames};
    }

    [[nodiscard]] RunSummary finish(std::size_t aTrailingBytes,
                                    std::size_t aBufferCapacity) && noexcept {
        mySummary.myTrailingBytes = aTrailingBytes;
        observeBufferCapacity(aBufferCapacity);
        return std::move(mySummary);
    }

private:
    RunSummary mySummary{};
};

}  // namespace bytespool::detail
