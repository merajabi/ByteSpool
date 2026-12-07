#pragma once

#include "Error.hpp"
#include "Framer.hpp"
#include "Source.hpp"
#include "StreamBuffer.hpp"
#include "Types.hpp"

#include <array>
#include <concepts>
#include <cstddef>
#include <functional>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace bytespool {

struct ReaderConfig {
    std::size_t myChunkSize{1U << 20U};
};

struct FrameInfo {
    std::size_t myIndex;       // Zero-based frame index.
    std::size_t myByteOffset;  // Offset of the frame in the complete input stream.
};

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
};

// OnFrame: FrameOutcome(Bytes frame, const FrameInfo&)
// OnError: ErrorAction(const ErrorContext&)
template <typename TCallback>
concept FrameCallback =
    std::invocable<TCallback&, Bytes, const FrameInfo&> &&
    std::convertible_to<
        std::invoke_result_t<TCallback&, Bytes, const FrameInfo&>, FrameOutcome>;

template <typename TCallback>
concept ErrorCallback =
    std::invocable<TCallback&, const ErrorContext&> &&
    std::convertible_to<
        std::invoke_result_t<TCallback&, const ErrorContext&>, ErrorAction>;

// Drives a source and framer. It owns the source and buffer; callbacks receive
// non-owning frame views that are valid only until the callback returns.
template <ByteSource TSource, FramerPolicy TFramer>
class StreamReader {
public:
    StreamReader(TSource aSource, TFramer aFramer, ReaderConfig aConfig = {})
        : mySource(std::move(aSource)),
          myFramer(std::move(aFramer)),
          myConfig(aConfig),
          myBuffer(aConfig.myChunkSize, requiredCapacity(aConfig.myChunkSize)) {}

    // Returns a summary for processing failures. If OnError itself throws,
    // that exception propagates and no summary is returned.
    template <FrameCallback TOnFrame, ErrorCallback TOnError>
    [[nodiscard]] RunSummary run(TOnFrame&& aOnFrame, TOnError&& aOnError) {
        RunState state{};

        while (true) {
            if (processBufferedFrames(state, aOnFrame, aOnError)) {
                return state.mySummary;
            }

            switch (readNextChunk()) {
                case ReadStatus::DataAvailable:
                    continue;
                case ReadStatus::EndOfInput:
                    finishAtEndOfInput(state, aOnError);
                    return state.mySummary;
                case ReadStatus::SourceFailed:
                    stopWithError(state, ErrorCode::SourceFailed,
                                  RunStatus::SourceFailed, aOnError);
                    return state.mySummary;
                case ReadStatus::LimitExceeded:
                    stopWithError(state, ErrorCode::LimitExceeded,
                                  RunStatus::LimitExceeded, aOnError);
                    return state.mySummary;
            }
        }
    }

private:
    struct RunState {
        RunSummary mySummary{};
    };

    enum class ReadStatus {
        DataAvailable,
        EndOfInput,
        SourceFailed,
        LimitExceeded
    };

    [[nodiscard]] static std::size_t requiredCapacity(std::size_t aChunkSize) {
        constexpr std::size_t maxFrameSize = TFramer::MaxFrameSize;
        if (aChunkSize == 0 ||
            aChunkSize > std::numeric_limits<std::size_t>::max() - maxFrameSize) {
            throw std::invalid_argument("invalid reader chunk size");
        }
        return maxFrameSize + aChunkSize;
    }

    template <FrameCallback TOnFrame, ErrorCallback TOnError>
    [[nodiscard]] bool processBufferedFrames(
        RunState& aState, TOnFrame& aOnFrame, TOnError& aOnError) {
        while (true) {
            const Bytes available = myBuffer.readable();
            const FrameResult result = myFramer.frame(available);

            if (result.myKind == FrameResult::Kind::NeedMore) {
                return false;
            }

            if (result.myKind == FrameResult::Kind::Error) {
                stopWithError(aState, result.myError,
                              RunStatus::StoppedByFramingError, aOnError);
                return true;
            }

            if (!isValidCompleteFrame(result, available.size())) {
                stopWithError(aState, ErrorCode::FrameTooShort,
                              RunStatus::StoppedByFramingError, aOnError);
                return true;
            }

            if (!canAccountForFrame(aState, result.myLength)) {
                stopWithError(aState, ErrorCode::LimitExceeded,
                              RunStatus::LimitExceeded, aOnError);
                return true;
            }

            const std::size_t frameOffset = aState.mySummary.myBytesConsumed;
            const std::size_t frameIndex = aState.mySummary.myFrames;
            const Bytes frame = available.first(result.myLength);
            const FrameInfo frameInfo{frameIndex, frameOffset};

            const CallbackResult callbackResult =
                invokeFrameCallback(aOnFrame, frame, frameInfo);

            // The callback has returned, so its view may now be invalidated.
            myBuffer.consume(result.myLength);
            ++aState.mySummary.myFrames;
            aState.mySummary.myBytesConsumed += result.myLength;

            if (callbackResult.myThrew) {
                stopWithError(aState, ErrorCode::CallbackFailed,
                              RunStatus::CallbackFailed, frameOffset, frameIndex,
                              aOnError);
                return true;
            }

            if (!handleFrameOutcome(aState, callbackResult.myOutcome,
                                    frameOffset, frameIndex, aOnError)) {
                return true;
            }
        }
    }

    [[nodiscard]] static bool isValidCompleteFrame(
        const FrameResult& aResult, std::size_t aAvailableSize) noexcept {
        return aResult.myKind == FrameResult::Kind::Complete &&
               aResult.myLength > 0 &&
               aResult.myLength <= TFramer::MaxFrameSize &&
               aResult.myLength <= aAvailableSize;
    }

    [[nodiscard]] static bool canAccountForFrame(
        const RunState& aState, std::size_t aFrameLength) noexcept {
        return aState.mySummary.myFrames < std::numeric_limits<std::size_t>::max() &&
               aFrameLength <= std::numeric_limits<std::size_t>::max() -
                                   aState.mySummary.myBytesConsumed;
    }

    struct CallbackResult {
        FrameOutcome myOutcome{FrameAction::Continue};
        bool myThrew{false};
    };

    template <FrameCallback TOnFrame>
    [[nodiscard]] static CallbackResult invokeFrameCallback(
        TOnFrame& aOnFrame, Bytes aFrame, const FrameInfo& aFrameInfo) {
        try {
            return {FrameOutcome{std::invoke(aOnFrame, aFrame, aFrameInfo)}, false};
        } catch (...) {
            return {std::unexpected(ErrorCode::CallbackFailed), true};
        }
    }

    template <ErrorCallback TOnError>
    [[nodiscard]] bool handleFrameOutcome(
        RunState& aState, const FrameOutcome& aOutcome,
        std::size_t aFrameOffset, std::size_t aFrameIndex,
        TOnError& aOnError) {
        if (!aOutcome.has_value()) {
            const ErrorCode error = aOutcome.error();
            const Severity severity = severityOf(error);
            const ErrorAction action = notifyError(
                aState, error, severity, aFrameOffset, aFrameIndex, aOnError);

            if (severity == Severity::Fatal) {
                aState.mySummary.myStatus = fatalStatusFor(error);
                return false;
            }
            if (action == ErrorAction::Stop) {
                aState.mySummary.myStatus = RunStatus::StoppedByUser;
                return false;
            }
            return true;
        }

        if (aOutcome.value() == FrameAction::Stop) {
            aState.mySummary.myStatus = RunStatus::StoppedByUser;
            return false;
        }

        return true;
    }

    [[nodiscard]] ReadStatus readNextChunk() {
        // No callback is active here, so compaction may safely move the data.
        myBuffer.compact();

        auto reservation = myBuffer.prepareWrite(myConfig.myChunkSize);
        if (!reservation.has_value()) {
            return ReadStatus::LimitExceeded;
        }

        const MutableBytes readTarget = reservation->first(myConfig.myChunkSize);
        const ReadResult readResult = readFromSource(readTarget);
        if (!readResult.has_value()) {
            myBuffer.commit(0);
            return ReadStatus::SourceFailed;
        }

        const std::size_t bytesRead = readResult.value();
        if (bytesRead > readTarget.size()) {
            myBuffer.commit(0);
            return ReadStatus::SourceFailed;
        }

        myBuffer.commit(bytesRead);
        return bytesRead == 0 ? ReadStatus::EndOfInput
                              : ReadStatus::DataAvailable;
    }

    [[nodiscard]] ReadResult readFromSource(MutableBytes aOutput) {
        try {
            return mySource.read(aOutput);
        } catch (...) {
            // ByteSource::read must not throw. Contain a non-conforming source.
            return std::unexpected(
                SourceError{SourceErrorCode::ReadFailed, 0});
        }
    }

    template <ErrorCallback TOnError>
    void finishAtEndOfInput(RunState& aState, TOnError& aOnError) {
        const std::size_t trailingBytes = myBuffer.size();
        if (trailingBytes == 0) {
            aState.mySummary.myStatus = RunStatus::CompletedEof;
            return;
        }

        aState.mySummary.myTrailingBytes = trailingBytes;
        static_cast<void>(notifyError(
            aState, ErrorCode::TruncatedFrame, Severity::Fatal,
            aState.mySummary.myBytesConsumed, aState.mySummary.myFrames, aOnError));
        aState.mySummary.myStatus = RunStatus::CompletedWithTrailingBytes;
    }

    template <ErrorCallback TOnError>
    void stopWithError(RunState& aState, ErrorCode aCode, RunStatus aStatus,
                       TOnError& aOnError) {
        stopWithError(aState, aCode, aStatus,
                      aState.mySummary.myBytesConsumed,
                      aState.mySummary.myFrames, aOnError);
    }

    template <ErrorCallback TOnError>
    void stopWithError(RunState& aState, ErrorCode aCode, RunStatus aStatus,
                       std::size_t aByteOffset, std::size_t aFrameIndex,
                       TOnError& aOnError) {
        static_cast<void>(notifyError(
            aState, aCode, Severity::Fatal, aByteOffset, aFrameIndex, aOnError));
        aState.mySummary.myStatus = aStatus;
    }

    template <ErrorCallback TOnError>
    [[nodiscard]] static ErrorAction notifyError(
        RunState& aState, ErrorCode aCode, Severity aSeverity,
        std::size_t aByteOffset, std::size_t aFrameIndex,
        TOnError& aOnError) {
        const std::size_t errorIndex = static_cast<std::size_t>(aCode);
        if (errorIndex < aState.mySummary.myErrorsByCode.size()) {
            ++aState.mySummary.myErrorsByCode[errorIndex];
        }
        ++aState.mySummary.myErrors;

        const ErrorContext context{aCode, aSeverity, aByteOffset, aFrameIndex};
        return std::invoke(aOnError, context);
    }

    [[nodiscard]] static RunStatus fatalStatusFor(ErrorCode aCode) noexcept {
        switch (aCode) {
            case ErrorCode::FrameTooLarge:
            case ErrorCode::FrameTooShort:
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
                // These are recoverable by contract; this fallback is defensive.
                return RunStatus::StoppedByFramingError;
        }
        return RunStatus::StoppedByFramingError;
    }

    TSource mySource;
    TFramer myFramer;
    ReaderConfig myConfig;
    StreamBuffer myBuffer;
};

}  // namespace bytespool
