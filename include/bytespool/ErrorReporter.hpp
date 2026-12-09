#pragma once

#include "Callbacks.hpp"
#include "Error.hpp"
#include "RunSummary.hpp"
#include "RunRecorder.hpp"

#include <functional>

namespace bytespool::detail {

[[nodiscard]] constexpr RunStatus statusFor(ErrorCode aCode) noexcept {
    switch (aCode) {
        case ErrorCode::FrameTooLarge:
        case ErrorCode::FrameTooShort:
        case ErrorCode::InvalidFramerResult:
            return RunStatus::StoppedByFramingError;
        case ErrorCode::TruncatedFrame:
            return RunStatus::CompletedWithTrailingBytes;
        case ErrorCode::CallbackFailed:
            return RunStatus::CallbackFailed;
        case ErrorCode::SourceFailed:
            return RunStatus::SourceFailed;
        case ErrorCode::LimitExceeded:
            return RunStatus::LimitExceeded;
        case ErrorCode::UnknownType:
        case ErrorCode::MessageTooShort:
        case ErrorCode::HandlerFailed:
            return RunStatus::StoppedByUser;
    }
    return RunStatus::StoppedByFramingError;
}

/// Counts an error, tells the user callback, and (for fatal errors) sets the run status.
template <ErrorCallback TOnError>
class ErrorReporter {
public:
    ErrorReporter(RunRecorder& aRecorder, TOnError& aOnError) noexcept
        : myRecorder(aRecorder), myOnError(aOnError) {}

    /// Recoverable path: the caller decides what to do with the answer.
    [[nodiscard]] ErrorAction report(ErrorCode aCode, StreamPosition aPosition) {
        myRecorder.recordError(aCode);
        return std::invoke(
            myOnError,
            ErrorContext{aCode, aPosition.myByteOffset, aPosition.myFrameIndex});
    }

    /// Fatal path: the callback's answer is ignored and the status is set.
    void fail(ErrorCode aCode, StreamPosition aPosition) {
        static_cast<void>(report(aCode, aPosition));
        myRecorder.setStatus(statusFor(aCode));
    }

    void failHere(ErrorCode aCode) { fail(aCode, myRecorder.position()); }

    void stopByUser() noexcept { myRecorder.setStatus(RunStatus::StoppedByUser); }

private:
    RunRecorder& myRecorder;
    TOnError& myOnError;
};

}  // namespace bytespool::detail
