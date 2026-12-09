#pragma once

#include "Callbacks.hpp"
#include "Error.hpp"
#include "FramerPolicy.hpp"
#include "StreamBuffer.hpp"
#include "Types.hpp"
#include "ErrorReporter.hpp"
#include "GuardedInvoke.hpp"
#include "RunRecorder.hpp"

#include <cstddef>
#include <utility>

namespace bytespool::detail {

enum class ProcessStatus { NeedMoreData, Stop };

/// Extracts complete frames from a StreamBuffer and delivers them to the user.
template <FramerPolicy TFramer>
class FrameProcessor {
public:
    explicit FrameProcessor(TFramer aFramer) : myFramer(std::move(aFramer)) {}

    /// Delivers every complete frame currently buffered.
    /// Returns Stop when the run must end (the status is already recorded).
    template <FrameCallback TOnFrame, ErrorCallback TOnError>
    [[nodiscard]] ProcessStatus processAvailable(
        StreamBuffer& aBuffer, RunRecorder& aRecorder, TOnFrame& aOnFrame,
        ErrorReporter<TOnError>& aReporter) {
        while (true) {
            const Bytes available = aBuffer.readable();
            const FrameResult result = myFramer.frame(available);

            if (result.isNeedMore()) {
                return ProcessStatus::NeedMoreData;
            }
            if (result.isError()) {
                aReporter.failHere(result.error());
                return ProcessStatus::Stop;
            }

            const std::size_t frameLength = result.length();
            if (!isPlausibleLength(frameLength, available.size())) {
                aReporter.failHere(ErrorCode::InvalidFramerResult);
                return ProcessStatus::Stop;
            }

            const StreamPosition position = aRecorder.position();
            const FrameInfo frameInfo{position.myFrameIndex, position.myByteOffset};
            const Bytes frame = available.first(frameLength);
            auto invocation = invokeGuarded(aOnFrame, frame, frameInfo);

            // The callback has returned, so its view may now be invalidated.
            aBuffer.consume(frameLength);
            aRecorder.recordFrame(frameLength);

            if (!invocation) {
                aRecorder.setCallbackException(invocation.error());
                aReporter.fail(ErrorCode::CallbackFailed, position);
                return ProcessStatus::Stop;
            }

            const FrameOutcome outcome = std::move(*invocation);
            if (!shouldContinue(outcome, position, aReporter)) {
                return ProcessStatus::Stop;
            }
        }
    }

private:
    [[nodiscard]] static constexpr bool isPlausibleLength(
        std::size_t aLength, std::size_t aAvailable) noexcept {
        return aLength != 0 && aLength <= TFramer::MaxFrameSize && aLength <= aAvailable;
    }

    template <ErrorCallback TOnError>
    [[nodiscard]] static bool shouldContinue(
        const FrameOutcome& aOutcome, StreamPosition aPosition,
        ErrorReporter<TOnError>& aReporter) {
        if (!aOutcome) {
            const ErrorAction action =
                aReporter.report(toErrorCode(aOutcome.error()), aPosition);
            if (action == ErrorAction::Stop) {
                aReporter.stopByUser();
                return false;
            }
            return true;
        }
        if (*aOutcome == FrameAction::Stop) {
            aReporter.stopByUser();
            return false;
        }
        return true;
    }

    TFramer myFramer;
};

}  // namespace bytespool::detail
