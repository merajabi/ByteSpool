/**
 * @file FrameProcessor.hpp
 * @brief Logic for extracting and dispatching frames from a StreamBuffer.
 */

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

/// Status of frame processing: whether more data is needed or the run must stop.
enum class ProcessStatus { NeedMoreData, Stop };

/**
 * @brief Extracts complete frames from a StreamBuffer and delivers them to user callbacks.
 * @tparam TFramer The framing policy type.
 */
template <FramerPolicy TFramer>
class FrameProcessor {
public:
    /**
     * @brief Constructs a processor with a given framing policy.
     * @param[in] aFramer Framing policy moved into the processor.
     */
    explicit FrameProcessor(TFramer aFramer) : myFramer(std::move(aFramer)) {}

    /**
     * @brief Delivers all complete frames currently available in the buffer.
     * @details Drains frames in a loop: frame length is validated against
     *          MaxFrameSize before delivery, the frame bytes are consumed from
     *          the buffer only after the callback returns (so a throwing
     *          callback still leaves the stream consistent), and any error
     *          outcome is routed to the reporter.
     * @tparam TOnFrame The frame-processing callback type.
     * @tparam TOnError The error-processing callback type.
     * @param[in,out] aBuffer The StreamBuffer to process.
     * @param[in,out] aRecorder The diagnostic runner recorder.
     * @param[in,out] aOnFrame The user frame callback.
     * @param[in,out] aReporter The internal error reporter.
     * @return ProcessStatus::NeedMoreData when the buffer has no complete
     *         frame left; ProcessStatus::Stop when an error, an invalid
     *         framer result, or a user Stop request ended the run.
     */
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

            // Callback returned; buffer consumption follows.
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
    /**
     * @brief Checks if a frame length is valid according to the framer and available data.
     * @param[in] aLength Frame length reported by the framer.
     * @param[in] aAvailable Bytes currently readable in the buffer.
     * @return True if the length is non-zero and fits both the framer's
     *         MaxFrameSize and the readable bytes.
     */
    [[nodiscard]] static constexpr bool isPlausibleLength(
        std::size_t aLength, std::size_t aAvailable) noexcept {
        return aLength != 0 && aLength <= TFramer::MaxFrameSize && aLength <= aAvailable;
    }

    /**
     * @brief Checks if processing should continue based on user callback outcomes.
     * @details A failed outcome is routed through the reporter, which maps it
     *          to a run status and asks the user error callback whether to
     *          continue. An explicit FrameAction::Stop always ends the run.
     * @param[in] aOutcome Result of the user frame callback.
     * @param[in] aPosition Stream position where the frame was delivered.
     * @param[in,out] aReporter Reporter used to count the error and consult
     *                           the user error callback.
     * @return True to keep draining the buffer; false when the run must stop.
     */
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

    TFramer myFramer; ///< The framing policy instance.
};

}  // namespace bytespool::detail
