#pragma once

#include "Error.hpp"
#include "Source.hpp"

#include <array>
#include <cstddef>
#include <exception>
#include <optional>

namespace bytespool {

enum class RunStatus {
    CompletedEof,
    CompletedWithTrailingBytes,
    StoppedByFramingError,
    StoppedByUser,
    SourceFailed,
    LimitExceeded,
    CallbackFailed
};

struct RunSummary {
    RunStatus myStatus{RunStatus::CompletedEof};
    std::size_t myFrames{0};
    std::size_t myBytesConsumed{0};
    std::size_t myTrailingBytes{0};
    std::size_t myErrors{0};
    std::array<std::size_t, ErrorCodeCount> myErrorsByCode{};
    std::optional<SourceError> mySourceError;
    std::exception_ptr myCallbackException;
    std::size_t myPeakBufferCapacity{0};
};

}  // namespace bytespool
