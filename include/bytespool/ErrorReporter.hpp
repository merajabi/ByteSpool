/**
 * @file ErrorReporter.hpp
 * @brief Helper for managing error-reporting and run-status updates.
 */

#pragma once

#include "Callbacks.hpp"
#include "Error.hpp"
#include "RunSummary.hpp"
#include "RunRecorder.hpp"

#include <functional>

namespace bytespool::detail {

/**
 * @brief Internal helper mapping internal frame errors to top-level reader statuses.
 * 
 * @param[in] aCode The error code reported.
 * @return The corresponding run-level status code.
 */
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

/**
 * @brief Counts an error, notifies the user callback, and tracks fatal run status.
 * 
 * Centralizes error logging to the recorder and user-defined notification.
 * 
 * @tparam TOnError Error callback type (must satisfy ErrorCallback concept).
 */
template <ErrorCallback TOnError>
class ErrorReporter {
public:
    /**
     * @brief Constructs an error reporter for a specific recorder and callback.
     * 
     * @param[in,out] aRecorder The tracker to update on errors.
     * @param[in,out] aOnError The user callback to notify.
     */
    ErrorReporter(RunRecorder& aRecorder, TOnError& aOnError) noexcept
        : myRecorder(aRecorder), myOnError(aOnError) {}

    /**
     * @brief Reports a recoverable error.
     * 
     * Records the error and executes the user callback to determine continue/stop.
     * 
     * @param[in] aCode The error encountered.
     * @param[in] aPosition The position in the stream where it occurred.
     * @return The action requested by the user callback (Continue/Stop).
     */
    [[nodiscard]] ErrorAction report(ErrorCode aCode, StreamPosition aPosition) {
        myRecorder.recordError(aCode);
        return std::invoke(
            myOnError,
            ErrorContext{aCode, aPosition.myByteOffset, aPosition.myFrameIndex});
    }

    /**
     * @brief Reports a fatal error and updates the run status to terminated.
     * 
     * Calls report() and transitions the run status to a terminal state.
     * 
     * @param[in] aCode The error encountered.
     * @param[in] aPosition The position in the stream where it occurred.
     */
    void fail(ErrorCode aCode, StreamPosition aPosition) {
        static_cast<void>(report(aCode, aPosition));
        myRecorder.setStatus(statusFor(aCode));
    }

    /**
     * @brief Helper for reporting a fatal error at the current stream position.
     * 
     * @param[in] aCode The error encountered.
     */
    void failHere(ErrorCode aCode) { fail(aCode, myRecorder.position()); }

    /**
     * @brief Sets the run status to StoppedByUser.
     */
    void stopByUser() noexcept { myRecorder.setStatus(RunStatus::StoppedByUser); }

private:
    RunRecorder& myRecorder; ///< Diagnostic tracker.
    TOnError& myOnError;    ///< User-provided error callback.
};

}  // namespace bytespool::detail
