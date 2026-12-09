/**
 * @file StreamReader.hpp
 * @brief High-level streaming reader pipeline engine.
 */

#pragma once

#include "Callbacks.hpp"
#include "Error.hpp"
#include "FramerPolicy.hpp"
#include "ReaderConfig.hpp"
#include "RunSummary.hpp"
#include "Source.hpp"
#include "StreamBuffer.hpp"
#include "ChunkReader.hpp"
#include "ErrorReporter.hpp"
#include "FrameProcessor.hpp"
#include "RunRecorder.hpp"

#include <stdexcept>
#include <type_traits>
#include <utility>

namespace bytespool {

/**
 * @brief Drives a ByteSource and a FramerPolicy to extract frames.
 * @details Composes detail::ChunkReader (source I/O), detail::FrameProcessor
 *          (framing and callback dispatch) and a StreamBuffer. A reader is
 *          single-use: run() throws std::logic_error on a second call.
 *          Frame views passed to callbacks are valid only until the callback
 *          returns, because the buffer may consume/compact them afterwards.
 * @tparam TSource Source type (must satisfy ByteSource).
 * @tparam TFramer Framer implementation (must satisfy FramerPolicy).
 */
template <ByteSource TSource, FramerPolicy TFramer>
class StreamReader {
public:
    /**
     * @brief Constructs a reader.
     * @param[in] aSource Data input source.
     * @param[in] aFramer Framing policy.
     * @param[in] aConfig Reader runtime configuration.
     */
    StreamReader(TSource aSource, TFramer aFramer, ReaderConfig aConfig = {})
        : myChunkReader(std::move(aSource), aConfig.myChunkSize),
          myFrameProcessor(std::move(aFramer)),
          myBuffer(aConfig.myChunkSize,
                   detail::requiredBufferCapacity(aConfig.myChunkSize,
                                                  TFramer::MaxFrameSize)) {}

    /**
     * @brief Runs the streaming parser until the source is exhausted or aborted.
     * @tparam TOnFrame Frame-processing callback (must satisfy FrameCallback).
     * @tparam TOnError Error-processing callback (must satisfy ErrorCallback).
     * @param[in] aOnFrame Invoked for every complete frame.
     * @param[in] aOnError Invoked on errors; may request Stop.
     * @return Aggregate RunSummary of the execution.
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
        detail::ErrorReporter<std::remove_reference_t<TOnError>> reporter{recorder, aOnError};

        while (true) {
            if (myFrameProcessor.processAvailable(myBuffer, recorder, aOnFrame, reporter) ==
                detail::ProcessStatus::Stop) {
                return finish(recorder);
            }

            const detail::ChunkResult chunk = myChunkReader.readInto(myBuffer);
            recorder.observeBufferCapacity(myBuffer.capacity());

            switch (chunk.myStatus) {
                case detail::ChunkStatus::DataAvailable:
                    break;
                case detail::ChunkStatus::EndOfInput:
                    if (myBuffer.size() == 0) {
                        recorder.setStatus(RunStatus::CompletedEof);
                    } else {
                        reporter.failHere(ErrorCode::TruncatedFrame);
                    }
                    return finish(recorder);
                case detail::ChunkStatus::SourceFailed:
                    if (chunk.mySourceError) {
                        recorder.setSourceError(*chunk.mySourceError);
                    }
                    reporter.failHere(ErrorCode::SourceFailed);
                    return finish(recorder);
                case detail::ChunkStatus::LimitExceeded:
                    reporter.failHere(ErrorCode::LimitExceeded);
                    return finish(recorder);
            }
        }
    }

private:
    /**
     * @brief Finalizes the run and returns the aggregate summary.
     * @param[in,out] aRecorder Recorder to finish (moved from).
     * @return The completed RunSummary.
     */
    [[nodiscard]] RunSummary finish(detail::RunRecorder& aRecorder) const noexcept {
        return std::move(aRecorder).finish(myBuffer.size(), myBuffer.capacity());
    }

    detail::ChunkReader<TSource> myChunkReader;   ///< Source-to-buffer I/O layer.
    detail::FrameProcessor<TFramer> myFrameProcessor; ///< Framing and callback dispatch.
    StreamBuffer myBuffer;                        ///< Unread byte buffer.
    bool myHasRun{false};                         ///< Single-use guard for run().
};

}  // namespace bytespool
