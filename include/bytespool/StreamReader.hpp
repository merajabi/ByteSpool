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
 * Drives a ByteSource and a FramerPolicy. A reader is single-use. Frame views
 * passed to callbacks are valid only until the callback returns.
 */
template <ByteSource TSource, FramerPolicy TFramer>
class StreamReader {
public:
    StreamReader(TSource aSource, TFramer aFramer, ReaderConfig aConfig = {})
        : myChunkReader(std::move(aSource), aConfig.myChunkSize),
          myFrameProcessor(std::move(aFramer)),
          myBuffer(aConfig.myChunkSize,
                   detail::requiredBufferCapacity(aConfig.myChunkSize,
                                                  TFramer::MaxFrameSize)) {}

    /// @throws std::logic_error if called more than once.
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
    [[nodiscard]] RunSummary finish(detail::RunRecorder& aRecorder) const noexcept {
        return std::move(aRecorder).finish(myBuffer.size(), myBuffer.capacity());
    }

    detail::ChunkReader<TSource> myChunkReader;
    detail::FrameProcessor<TFramer> myFrameProcessor;
    StreamBuffer myBuffer;
    bool myHasRun{false};
};

}  // namespace bytespool
