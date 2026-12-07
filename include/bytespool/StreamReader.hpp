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

    // Returns a summary for all processing failures. If OnError itself throws,
    // that exception propagates and no summary is returned.
    template <FrameCallback TOnFrame, ErrorCallback TOnError>
    [[nodiscard]] RunSummary run(TOnFrame&& aOnFrame, TOnError&& aOnError) {
        RunSummary summary{};

        const auto notifyError = [&](ErrorCode aCode, Severity aSeverity,
                                     std::size_t aByteOffset,
                                     std::size_t aFrameIndex) -> ErrorAction {
            const std::size_t errorIndex = static_cast<std::size_t>(aCode);
            ++summary.myErrors;
            ++summary.myErrorsByCode[errorIndex];

            const ErrorContext context{
                aCode, aSeverity, aByteOffset, aFrameIndex};
            return std::invoke(aOnError, context);
        };

        const auto stopWithError = [&](ErrorCode aCode, Severity aSeverity,
                                       std::size_t aByteOffset,
                                       std::size_t aFrameIndex,
                                       RunStatus aStatus) {
            static_cast<void>(notifyError(
                aCode, aSeverity, aByteOffset, aFrameIndex));
            summary.myStatus = aStatus;
        };

        while (true) {
            // Process every complete frame already in the buffer before asking
            // the source for another chunk.
            while (true) {
                const Bytes available = myBuffer.readable();
                const FrameResult result = myFramer.frame(available);

                if (result.myKind == FrameResult::Kind::NeedMore) {
                    break;
                }

                if (result.myKind == FrameResult::Kind::Error) {
                    stopWithError(result.myError, Severity::Fatal,
                                  summary.myBytesConsumed, summary.myFrames,
                                  RunStatus::StoppedByFramingError);
                    return summary;
                }

                if (result.myKind != FrameResult::Kind::Complete ||
                    result.myLength == 0) {
                    stopWithError(ErrorCode::FrameTooShort, Severity::Fatal,
                                  summary.myBytesConsumed, summary.myFrames,
                                  RunStatus::StoppedByFramingError);
                    return summary;
                }

                if (result.myLength > TFramer::MaxFrameSize) {
                    stopWithError(ErrorCode::FrameTooLarge, Severity::Fatal,
                                  summary.myBytesConsumed, summary.myFrames,
                                  RunStatus::StoppedByFramingError);
                    return summary;
                }

                if (result.myLength > available.size()) {
                    // A framer must not claim completion until all frame bytes
                    // are available. Fail safely rather than reading past data.
                    stopWithError(ErrorCode::FrameTooShort, Severity::Fatal,
                                  summary.myBytesConsumed, summary.myFrames,
                                  RunStatus::StoppedByFramingError);
                    return summary;
                }

                if (summary.myFrames == std::numeric_limits<std::size_t>::max() ||
                    result.myLength >
                        std::numeric_limits<std::size_t>::max() - summary.myBytesConsumed) {
                    stopWithError(ErrorCode::LimitExceeded, Severity::Fatal,
                                  summary.myBytesConsumed, summary.myFrames,
                                  RunStatus::LimitExceeded);
                    return summary;
                }

                const std::size_t frameOffset = summary.myBytesConsumed;
                const std::size_t frameIndex = summary.myFrames;
                const Bytes frame = available.first(result.myLength);
                const FrameInfo frameInfo{frameIndex, frameOffset};

                bool callbackThrew = false;
                const FrameOutcome outcome = [&]() -> FrameOutcome {
                    try {
                        return std::invoke(aOnFrame, frame, frameInfo);
                    } catch (...) {
                        callbackThrew = true;
                        return std::unexpected(ErrorCode::CallbackFailed);
                    }
                }();

                // The callback has returned, so its frame view may now be
                // invalidated by consuming or compacting the buffer.
                myBuffer.consume(result.myLength);
                ++summary.myFrames;
                summary.myBytesConsumed += result.myLength;

                if (callbackThrew) {
                    stopWithError(ErrorCode::CallbackFailed, Severity::Fatal,
                                  frameOffset, frameIndex, RunStatus::CallbackFailed);
                    return summary;
                }

                if (!outcome.has_value()) {
                    const ErrorCode error = outcome.error();
                    const Severity severity = severityOf(error);
                    const ErrorAction action = notifyError(
                        error, severity, frameOffset, frameIndex);

                    if (severity == Severity::Fatal) {
                        summary.myStatus = fatalStatusFor(error);
                        return summary;
                    }
                    if (action == ErrorAction::Stop) {
                        summary.myStatus = RunStatus::StoppedByUser;
                        return summary;
                    }
                    continue;
                }

                if (outcome.value() == FrameAction::Stop) {
                    summary.myStatus = RunStatus::StoppedByUser;
                    return summary;
                }
            }

            // The inner loop exits only when the framer requests more input.
            // Compact at most once between read cycles. prepareWrite() may
            // also compact defensively, but after this call the read position
            // is zero and it will not need to do so again for this cycle.
            myBuffer.compact();
            auto reservation = myBuffer.prepareWrite(myConfig.myChunkSize);
            if (!reservation.has_value()) {
                stopWithError(ErrorCode::LimitExceeded, Severity::Fatal,
                              summary.myBytesConsumed, summary.myFrames,
                              RunStatus::LimitExceeded);
                return summary;
            }

            const MutableBytes readTarget = reservation->first(myConfig.myChunkSize);
            const ReadResult readResult = [&]() -> ReadResult {
                try {
                    return mySource.read(readTarget);
                } catch (...) {
                    // ByteSource::read is specified not to throw. Treat a
                    // violating implementation like an ordinary source error.
                    return std::unexpected(
                        SourceError{SourceErrorCode::ReadFailed, 0});
                }
            }();

            if (!readResult.has_value()) {
                myBuffer.commit(0);
                stopWithError(ErrorCode::SourceFailed, Severity::Fatal,
                              summary.myBytesConsumed, summary.myFrames,
                              RunStatus::SourceFailed);
                return summary;
            }

            const std::size_t bytesRead = readResult.value();
            if (bytesRead > readTarget.size()) {
                myBuffer.commit(0);
                stopWithError(ErrorCode::SourceFailed, Severity::Fatal,
                              summary.myBytesConsumed, summary.myFrames,
                              RunStatus::SourceFailed);
                return summary;
            }

            myBuffer.commit(bytesRead);
            if (bytesRead != 0) {
                continue;
            }

            // A clean EOF with an empty buffer is normal. Any remaining bytes
            // are an incomplete header or frame and are reported exactly once.
            if (myBuffer.size() == 0) {
                summary.myStatus = RunStatus::CompletedEof;
                return summary;
            }

            summary.myTrailingBytes = myBuffer.size();
            static_cast<void>(notifyError(
                ErrorCode::TruncatedFrame, Severity::Fatal,
                summary.myBytesConsumed, summary.myFrames));
            summary.myStatus = RunStatus::CompletedWithTrailingBytes;
            return summary;
        }
    }

private:
    [[nodiscard]] static std::size_t requiredCapacity(std::size_t aChunkSize) {
        constexpr std::size_t maxFrameSize = TFramer::MaxFrameSize;
        if (aChunkSize == 0 ||
            aChunkSize > std::numeric_limits<std::size_t>::max() - maxFrameSize) {
            throw std::invalid_argument("invalid reader chunk size");
        }
        return maxFrameSize + aChunkSize;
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
                // These are recoverable by contract; this fallback is only
                // reached if the severity classification changes later.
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
