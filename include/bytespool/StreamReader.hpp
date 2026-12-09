/**
 * @file StreamReader.hpp
 * @brief High-level streaming reader pipeline engine.
 */

#pragma once

#include "Error.hpp"
#include "FramerPolicy.hpp"
#include "Source.hpp"
#include "StreamBuffer.hpp"
#include "Types.hpp"

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <exception>
#include <expected>
#include <functional>
#include <limits>
#include <new>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace bytespool {

/// Callback action result indicating whether to continue or abort parsing.
enum class FrameAction { Continue, Stop };
/// Error callback result indicating whether to continue or abort after framing/system error.
enum class ErrorAction { Continue, Stop };

/**
 * @brief Categorization of non-system framing errors.
 */
enum class FrameFailure { UnknownType, MessageTooShort, HandlerFailed };
/// Outcome of frame processing by a user callback.
using FrameOutcome = std::expected<FrameAction, FrameFailure>;

/**
 * @brief Maps non-system framing errors to top-level ErrorCodes.
 * @param[in] aFailure Mapping source.
 * @return Associated ErrorCode.
 */
[[nodiscard]] constexpr ErrorCode toErrorCode(FrameFailure aFailure) noexcept {
    switch (aFailure) {
        case FrameFailure::UnknownType:
            return ErrorCode::UnknownType;
        case FrameFailure::MessageTooShort:
            return ErrorCode::MessageTooShort;
        case FrameFailure::HandlerFailed:
            return ErrorCode::HandlerFailed;
    }
    return ErrorCode::HandlerFailed;
}

/**
 * @brief Reader operational parameters.
 */
struct ReaderConfig {
    std::size_t myChunkSize{1U << 20U}; ///< Input chunk size per read operation.
};

/**
 * @brief Diagnostic information about a processed frame.
 */
struct FrameInfo {
    std::size_t myIndex{0};       ///< Sequential frame index.
    std::size_t myByteOffset{0};  ///< Byte offset in input stream where the frame begins.

    /// Default equality comparison.
    friend constexpr bool operator==(const FrameInfo&, const FrameInfo&) = default;
};

/**
 * @brief Outcome of a StreamReader run.
 */
enum class RunStatus {
    CompletedEof,
    CompletedWithTrailingBytes,
    StoppedByFramingError,
    StoppedByUser,
    SourceFailed,
    LimitExceeded,
    CallbackFailed
};

/**
 * @brief Aggregate diagnostic summary of a processing run.
 */
struct RunSummary {
    RunStatus myStatus{RunStatus::CompletedEof}; ///< Final run status.
    std::size_t myFrames{0};                     ///< Total frames processed.
    std::size_t myBytesConsumed{0};              ///< Total bytes consumed by parsed frames.
    std::size_t myTrailingBytes{0};              ///< Bytes remaining in buffer at EOF.
    std::size_t myErrors{0};                     ///< Total number of errors encountered.
    std::array<std::size_t, ErrorCodeCount> myErrorsByCode{}; ///< Errors grouped by code.
    std::optional<SourceError> mySourceError;    ///< Captured I/O source error, if any.
    std::exception_ptr myCallbackException;      ///< Exception from user callback, if any.
    std::size_t myPeakBufferCapacity{0};         ///< Peak internal buffer size observed.
};

namespace detail {

/**
 * @brief Maps internal errors to high-level RunStatus.
 * @param[in] aCode Triggering ErrorCode.
 * @return Mapping RunStatus.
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
 * @brief Records diagnostic state during a streaming pass.
 */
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

    void setSourceError(SourceError aError) noexcept {
        mySummary.mySourceError = aError;
    }

    void setCallbackException(std::exception_ptr aException) noexcept {
        mySummary.myCallbackException = std::move(aException);
    }

    void setStatus(RunStatus aStatus) noexcept { mySummary.myStatus = aStatus; }

    [[nodiscard]] const RunSummary& summary() const noexcept { return mySummary; }

    [[nodiscard]] RunSummary finish(std::size_t aTrailingBytes,
                                    std::size_t aBufferCapacity) && noexcept {
        mySummary.myTrailingBytes = aTrailingBytes;
        observeBufferCapacity(aBufferCapacity);
        return std::move(mySummary);
    }

private:
    RunSummary mySummary{};
};

/**
 * @brief Guard wrapper around user-provided callbacks.
 */
template <typename TCallback, typename... TArgs>
    requires std::invocable<TCallback&, TArgs...>
[[nodiscard]] auto invokeGuarded(TCallback& aCallback, TArgs&&... aArgs) noexcept
    -> std::expected<
        std::remove_cvref_t<std::invoke_result_t<TCallback&, TArgs...>>,
        std::exception_ptr> {
    using Result = std::remove_cvref_t<std::invoke_result_t<TCallback&, TArgs...>>;
    try {
        return Result{std::invoke(aCallback, std::forward<TArgs>(aArgs)...)};
    } catch (...) {
        return std::unexpected(std::current_exception());
    }
}

}  // namespace detail

/**
 * @brief Concept verifying a callback type handles frame processing outcomes.
 */
template <typename TCallback>
concept FrameCallback =
    std::invocable<TCallback&, Bytes, const FrameInfo&> &&
    std::convertible_to<
        std::invoke_result_t<TCallback&, Bytes, const FrameInfo&>, FrameOutcome>;

/**
 * @brief Concept verifying a callback type handles error conditions.
 */
template <typename TCallback>
concept ErrorCallback =
    std::invocable<TCallback&, const ErrorContext&> &&
    std::convertible_to<std::invoke_result_t<TCallback&, const ErrorContext&>, ErrorAction>;

/**
 * @brief Drives a ByteSource and FramerPolicy to extract frames.
 * @details A reader instance is intended for single-use. The byte views passed
 *          to callbacks are valid only until the callback returns.
 * @tparam TSource Source type (must satisfy ByteSource).
 * @tparam TFramer Framer implementation (must satisfy FramerPolicy).
 */
template <ByteSource TSource, FramerPolicy TFramer>
class StreamReader {
public:
    /**
     * @brief Constructs a new reader.
     * @param[in] aSource Data input source.
     * @param[in] aFramer Framing parsing logic.
     * @param[in] aConfig Reader runtime configuration.
     */
    StreamReader(TSource aSource, TFramer aFramer, ReaderConfig aConfig = {})
        : mySource(std::move(aSource)),
          myFramer(std::move(aFramer)),
          myConfig(aConfig),
          myBuffer(aConfig.myChunkSize, requiredCapacity(aConfig.myChunkSize)) {}

    /**
     * @brief Runs the streaming parser until the source is exhausted or aborted.
     * @tparam TOnFrame Type of the frame-processing callback.
     * @tparam TOnError Type of the error-processing callback.
     * @param[in] aOnFrame Frame processing function.
     * @param[in] aOnError Error handler function.
     * @return Summary of the parsing execution.
     * @throws std::logic_error if called more than once.
     */
    template <FrameCallback TOnFrame, ErrorCallback TOnError>
    [[nodiscard]] RunSummary run(TOnFrame&& aOnFrame, TOnError&& aOnError) {
        if (myHasRun) {
            throw std::logic_error("StreamReader::run may be called only once");
        }
        myHasRun = true;

        detail::RunRecorder recorder;
        recorder.observeBufferCapacity(myBuffer.capacity());

        while (true) {
            if (processBufferedFrames(recorder, aOnFrame, aOnError) == ProcessStatus::Stop) {
                return finish(recorder);
            }

            switch (readNextChunk(recorder)) {
                case ReadStatus::DataAvailable:
                    break;
                case ReadStatus::EndOfInput:
                    finishAtEndOfInput(recorder, aOnError);
                    return finish(recorder);
                case ReadStatus::SourceFailed:
                    stopWithError(recorder, ErrorCode::SourceFailed,
                                  recorderContextOffset(recorder),
                                  recorderFrameIndex(recorder), aOnError);
                    return finish(recorder);
                case ReadStatus::LimitExceeded:
                    stopWithError(recorder, ErrorCode::LimitExceeded,
                                  recorderContextOffset(recorder),
                                  recorderFrameIndex(recorder), aOnError);
                    return finish(recorder);
            }
        }
    }

private:
    enum class ReadStatus { DataAvailable, EndOfInput, SourceFailed, LimitExceeded };
    enum class ProcessStatus { NeedMoreData, Stop };

    [[nodiscard]] static std::size_t requiredCapacity(std::size_t aChunkSize) {
        constexpr std::size_t maxFrameSize = TFramer::MaxFrameSize;
        if (aChunkSize == 0 ||
            aChunkSize > std::numeric_limits<std::size_t>::max() - maxFrameSize) {
            throw std::invalid_argument("invalid reader chunk size");
        }
        return maxFrameSize + aChunkSize;
    }

    template <FrameCallback TOnFrame, ErrorCallback TOnError>
    [[nodiscard]] ProcessStatus processBufferedFrames(
        detail::RunRecorder& aRecorder, TOnFrame& aOnFrame, TOnError& aOnError) {
        while (true) {
            const Bytes available = myBuffer.readable();
            const FrameResult result = myFramer.frame(available);

            if (result.isNeedMore()) {
                return ProcessStatus::NeedMoreData;
            }
            if (result.isError()) {
                stopWithError(aRecorder, result.error(),
                              recorderContextOffset(aRecorder),
                              recorderFrameIndex(aRecorder), aOnError);
                return ProcessStatus::Stop;
            }

            const std::size_t frameLength = result.length();
            if (frameLength == 0 || frameLength > TFramer::MaxFrameSize ||
                frameLength > available.size()) {
                stopWithError(aRecorder, ErrorCode::InvalidFramerResult,
                              recorderContextOffset(aRecorder),
                              recorderFrameIndex(aRecorder), aOnError);
                return ProcessStatus::Stop;
            }

            const FrameInfo frameInfo{
                recorderFrameIndex(aRecorder), recorderContextOffset(aRecorder)};
            const Bytes frame = available.first(frameLength);
            auto invocation = detail::invokeGuarded(aOnFrame, frame, frameInfo);

            myBuffer.consume(frameLength);
            aRecorder.recordFrame(frameLength);

            if (!invocation) {
                aRecorder.setCallbackException(invocation.error());
                stopWithError(aRecorder, ErrorCode::CallbackFailed,
                              frameInfo.myByteOffset, frameInfo.myIndex, aOnError);
                return ProcessStatus::Stop;
            }

            const FrameOutcome outcome = std::move(*invocation);
            if (!handleFrameOutcome(aRecorder, outcome, frameInfo, aOnError)) {
                return ProcessStatus::Stop;
            }
        }
    }

    template <ErrorCallback TOnError>
    [[nodiscard]] bool handleFrameOutcome(
        detail::RunRecorder& aRecorder, const FrameOutcome& aOutcome,
        const FrameInfo& aFrameInfo, TOnError& aOnError) {
        if (!aOutcome) {
            const ErrorCode error = toErrorCode(aOutcome.error());
            const ErrorAction action = notifyError(
                aRecorder, error, aFrameInfo.myByteOffset, aFrameInfo.myIndex, aOnError);
            if (action == ErrorAction::Stop) {
                aRecorder.setStatus(RunStatus::StoppedByUser);
                return false;
            }
            return true;
        }

        if (*aOutcome == FrameAction::Stop) {
            aRecorder.setStatus(RunStatus::StoppedByUser);
            return false;
        }
        return true;
    }

    [[nodiscard]] ReadStatus readNextChunk(detail::RunRecorder& aRecorder) {
        std::expected<MutableBytes, ErrorCode> reservation =
            std::unexpected(ErrorCode::LimitExceeded);
        try {
            reservation = myBuffer.prepareWrite(myConfig.myChunkSize);
        } catch (const std::bad_alloc&) {
            return ReadStatus::LimitExceeded;
        }

        if (!reservation) {
            return ReadStatus::LimitExceeded;
        }

        const MutableBytes readTarget = reservation->first(myConfig.myChunkSize);
        const ReadResult readResult = mySource.read(readTarget);
        if (!readResult) {
            myBuffer.cancelWrite();
            aRecorder.setSourceError(readResult.error());
            return ReadStatus::SourceFailed;
        }

        const std::size_t bytesRead = *readResult;
        if (bytesRead > readTarget.size()) {
            myBuffer.cancelWrite();
            aRecorder.setSourceError(
                SourceError{SourceErrorCode::InvalidReadSize, 0});
            return ReadStatus::SourceFailed;
        }

        myBuffer.commit(bytesRead);
        aRecorder.observeBufferCapacity(myBuffer.capacity());
        return bytesRead == 0 ? ReadStatus::EndOfInput : ReadStatus::DataAvailable;
    }

    template <ErrorCallback TOnError>
    void finishAtEndOfInput(detail::RunRecorder& aRecorder, TOnError& aOnError) {
        if (myBuffer.size() == 0) {
            aRecorder.setStatus(RunStatus::CompletedEof);
            return;
        }

        stopWithError(aRecorder, ErrorCode::TruncatedFrame,
                      recorderContextOffset(aRecorder),
                      recorderFrameIndex(aRecorder), aOnError);
    }

    template <ErrorCallback TOnError>
    void stopWithError(detail::RunRecorder& aRecorder, ErrorCode aCode,
                       std::size_t aByteOffset, std::size_t aFrameIndex,
                       TOnError& aOnError) {
        static_cast<void>(notifyError(
            aRecorder, aCode, aByteOffset, aFrameIndex, aOnError));
        aRecorder.setStatus(detail::statusFor(aCode));
    }

    template <ErrorCallback TOnError>
    [[nodiscard]] ErrorAction notifyError(
        detail::RunRecorder& aRecorder, ErrorCode aCode,
        std::size_t aByteOffset, std::size_t aFrameIndex,
        TOnError& aOnError) {
        aRecorder.recordError(aCode);
        return std::invoke(aOnError, ErrorContext{aCode, aByteOffset, aFrameIndex});
    }

    [[nodiscard]] static std::size_t recorderContextOffset(
        const detail::RunRecorder& aRecorder) noexcept {
        return aRecorder.summary().myBytesConsumed;
    }

    [[nodiscard]] static std::size_t recorderFrameIndex(
        const detail::RunRecorder& aRecorder) noexcept {
        return aRecorder.summary().myFrames;
    }

    [[nodiscard]] RunSummary finish(detail::RunRecorder& aRecorder) const noexcept {
        return std::move(aRecorder).finish(myBuffer.size(), myBuffer.capacity());
    }

    TSource mySource;
    TFramer myFramer;
    ReaderConfig myConfig;
    StreamBuffer myBuffer;
    bool myHasRun{false};
};

}  // namespace bytespool
