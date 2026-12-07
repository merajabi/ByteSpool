#include <bytespool.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

namespace {

std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

using LengthField = bytespool::Field<std::uint16_t, 0>;
using TestFramer = bytespool::LengthPrefixedFramer<
    LengthField, 2, 64, bytespool::LengthMeaning::PayloadOnly>;

std::vector<std::byte> makeFrame(std::initializer_list<unsigned int> aPayload) {
    std::vector<std::byte> frame;
    frame.reserve(2 + aPayload.size());
    frame.push_back(byte(static_cast<unsigned int>((aPayload.size() >> 8U) & 0xFFU)));
    frame.push_back(byte(static_cast<unsigned int>(aPayload.size() & 0xFFU)));
    for (const unsigned int value : aPayload) {
        frame.push_back(byte(value));
    }
    return frame;
}

std::vector<std::byte> concatenate(
    const std::vector<std::vector<std::byte>>& aFrames) {
    std::vector<std::byte> result;
    for (const auto& frame : aFrames) {
        result.insert(result.end(), frame.begin(), frame.end());
    }
    return result;
}

struct FailingSource {
    bytespool::ReadResult read(bytespool::MutableBytes) {
        return std::unexpected(
            bytespool::SourceError{bytespool::SourceErrorCode::ReadFailed, 5});
    }
};

struct FailingAfterFrameSource {
    explicit FailingAfterFrameSource(std::vector<std::byte> aFrame)
        : myFrame(std::move(aFrame)) {}

    bytespool::ReadResult read(bytespool::MutableBytes aOutput) {
        if (myPosition == myFrame.size()) {
            return std::unexpected(
                bytespool::SourceError{bytespool::SourceErrorCode::ReadFailed, 5});
        }
        const std::size_t count = std::min(aOutput.size(), myFrame.size() - myPosition);
        std::copy_n(myFrame.data() + myPosition, count, aOutput.data());
        myPosition += count;
        return count;
    }

    std::vector<std::byte> myFrame;
    std::size_t myPosition{0};
};

struct InvalidSizeSource {
    bytespool::ReadResult read(bytespool::MutableBytes aOutput) {
        return aOutput.size() + 1;
    }
};

struct ThrowingSource {
    bytespool::ReadResult read(bytespool::MutableBytes) {
        throw std::runtime_error("source violated its contract");
    }
};

static_assert(bytespool::ByteSource<FailingSource>);
static_assert(bytespool::ByteSource<FailingAfterFrameSource>);
static_assert(bytespool::ByteSource<InvalidSizeSource>);
static_assert(bytespool::ByteSource<ThrowingSource>);

}  // namespace

TEST(StreamReader, ChunkSizesProduceIdenticalFramesAndAccounting) {
    const auto frames = std::vector<std::vector<std::byte>>{
        makeFrame({0x11}), makeFrame({0x22, 0x23}), makeFrame({0x31, 0x32, 0x33})};
    const auto input = concatenate(frames);

    std::vector<std::vector<std::byte>> canonicalFrames;
    bytespool::RunSummary canonicalSummary{};

    for (const std::size_t chunkSize : {1U, 7U, 4096U, 1U << 20U}) {
        bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
            bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{chunkSize}};
        std::vector<std::vector<std::byte>> actualFrames;
        std::vector<bytespool::FrameInfo> frameInfo;

        const auto summary = reader.run(
            [&](bytespool::Bytes aFrame, const bytespool::FrameInfo& aInfo) {
                actualFrames.emplace_back(aFrame.begin(), aFrame.end());
                frameInfo.push_back(aInfo);
                return bytespool::FrameAction::Continue;
            },
            [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Continue; });

        EXPECT_EQ(actualFrames, frames);
        EXPECT_EQ(summary.myStatus, bytespool::RunStatus::CompletedEof);
        EXPECT_EQ(summary.myFrames, frames.size());
        EXPECT_EQ(summary.myBytesConsumed, input.size());
        EXPECT_EQ(summary.myTrailingBytes, 0U);
        EXPECT_EQ(summary.myErrors, 0U);
        ASSERT_EQ(frameInfo.size(), frames.size());
        EXPECT_EQ(frameInfo[0].myIndex, 0U);
        EXPECT_EQ(frameInfo[0].myByteOffset, 0U);
        EXPECT_EQ(frameInfo[1].myIndex, 1U);
        EXPECT_EQ(frameInfo[1].myByteOffset, frames[0].size());
        EXPECT_EQ(frameInfo[2].myIndex, 2U);
        EXPECT_EQ(frameInfo[2].myByteOffset, frames[0].size() + frames[1].size());

        if (chunkSize == 1U) {
            canonicalFrames = std::move(actualFrames);
            canonicalSummary = summary;
        } else {
            EXPECT_EQ(actualFrames, canonicalFrames);
            EXPECT_EQ(summary.myFrames, canonicalSummary.myFrames);
            EXPECT_EQ(summary.myBytesConsumed, canonicalSummary.myBytesConsumed);
            EXPECT_EQ(summary.myErrorsByCode, canonicalSummary.myErrorsByCode);
            EXPECT_EQ(summary.myStatus, canonicalSummary.myStatus);
        }
    }
}

TEST(StreamReader, ReadsAFrameLargerThanTheConfiguredChunk) {
    std::vector<std::byte> largeFrame{byte(0), byte(50)};
    for (unsigned int value = 0; value < 50; ++value) {
        largeFrame.push_back(byte(value));
    }

    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{largeFrame}, TestFramer{}, bytespool::ReaderConfig{1}};
    std::size_t receivedSize = 0;

    const auto summary = reader.run(
        [&](bytespool::Bytes aFrame, const bytespool::FrameInfo&) {
            receivedSize = aFrame.size();
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Continue; });

    EXPECT_EQ(receivedSize, 52U);
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::CompletedEof);
    EXPECT_EQ(summary.myFrames, 1U);
    EXPECT_EQ(summary.myBytesConsumed, 52U);
}

TEST(StreamReader, ReadsBinaryFilesThroughTheSameReaderInterface) {
    const auto inputFrames = std::vector<std::vector<std::byte>>{
        makeFrame({0x11}), makeFrame({0x22, 0x23})};
    const auto input = concatenate(inputFrames);
    const auto path = std::filesystem::temp_directory_path() /
                      "bytespool_stream_reader_file_test.bin";
    {
        std::ofstream output(path, std::ios::binary);
        ASSERT_TRUE(output.is_open());
        output.write(reinterpret_cast<const char*>(input.data()),
                     static_cast<std::streamsize>(input.size()));
        ASSERT_TRUE(output.good());
    }

    auto source = bytespool::FileSource::open(path);
    ASSERT_TRUE(source.has_value());
    bytespool::StreamReader<bytespool::FileSource, TestFramer> reader{
        std::move(*source), TestFramer{}, bytespool::ReaderConfig{7}};
    std::vector<std::vector<std::byte>> received;
    const auto summary = reader.run(
        [&](bytespool::Bytes aFrame, const bytespool::FrameInfo&) {
            received.emplace_back(aFrame.begin(), aFrame.end());
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Continue; });

    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    EXPECT_EQ(received, inputFrames);
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::CompletedEof);
    EXPECT_EQ(summary.myBytesConsumed, input.size());
}

TEST(StreamReader, EmptyInputCompletesAtEof) {
    const std::vector<std::byte> input;
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{7}};

    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Continue; });

    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::CompletedEof);
    EXPECT_EQ(summary.myFrames, 0U);
    EXPECT_EQ(summary.myErrors, 0U);
}

TEST(StreamReader, ReportsIncompleteHeaderAtEof) {
    const std::array input{byte(0x00)};
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{1}};
    std::vector<bytespool::ErrorContext> errors;

    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Continue;
        },
        [&](const bytespool::ErrorContext& aError) {
            errors.push_back(aError);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::CompletedWithTrailingBytes);
    EXPECT_EQ(summary.myTrailingBytes, 1U);
    EXPECT_EQ(summary.myErrors, 1U);
    EXPECT_EQ(summary.myErrorsByCode[static_cast<std::size_t>(bytespool::ErrorCode::TruncatedFrame)], 1U);
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_EQ(errors[0].myCode, bytespool::ErrorCode::TruncatedFrame);
    EXPECT_EQ(errors[0].mySeverity, bytespool::Severity::Fatal);
}

TEST(StreamReader, ReportsIncompletePayloadAfterCompleteFrames) {
    auto first = makeFrame({0xAA, 0xBB});
    auto second = makeFrame({0xCC, 0xDD, 0xEE});
    second.pop_back();
    const auto input = concatenate({first, second});

    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{3}};
    std::size_t delivered = 0;
    bytespool::ErrorContext error{};

    const auto summary = reader.run(
        [&](bytespool::Bytes, const bytespool::FrameInfo&) {
            ++delivered;
            return bytespool::FrameAction::Continue;
        },
        [&](const bytespool::ErrorContext& aError) {
            error = aError;
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(delivered, 1U);
    EXPECT_EQ(summary.myFrames, 1U);
    EXPECT_EQ(summary.myBytesConsumed, first.size());
    EXPECT_EQ(summary.myTrailingBytes, second.size());
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::CompletedWithTrailingBytes);
    EXPECT_EQ(error.myByteOffset, first.size());
    EXPECT_EQ(error.myFrameIndex, 1U);
}

TEST(StreamReader, StopsOnInvalidFrameLengthEvenWhenOnErrorRequestsContinue) {
    const auto input = std::vector<std::byte>{byte(0), byte(63)};  // max payload is 62.
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{4}};
    std::size_t errorCalls = 0;

    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Continue;
        },
        [&](const bytespool::ErrorContext& aError) {
            ++errorCalls;
            EXPECT_EQ(aError.myCode, bytespool::ErrorCode::FrameTooLarge);
            EXPECT_EQ(aError.mySeverity, bytespool::Severity::Fatal);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(errorCalls, 1U);
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::StoppedByFramingError);
    EXPECT_EQ(summary.myFrames, 0U);
    EXPECT_EQ(summary.myBytesConsumed, 0U);
    EXPECT_EQ(summary.myErrors, 1U);
}

TEST(StreamReader, ContinuesAfterRecoverableOnFrameError) {
    const auto first = makeFrame({0xA1});
    const auto second = makeFrame({0xB1, 0xB2});
    const auto input = concatenate({first, second});
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{5}};
    std::size_t callbackCount = 0;
    std::size_t errorCount = 0;

    const auto summary = reader.run(
        [&](bytespool::Bytes, const bytespool::FrameInfo&) -> bytespool::FrameOutcome {
            ++callbackCount;
            if (callbackCount == 1) {
                return std::unexpected(bytespool::ErrorCode::UnknownType);
            }
            return bytespool::FrameAction::Continue;
        },
        [&](const bytespool::ErrorContext& aError) {
            ++errorCount;
            EXPECT_EQ(aError.myCode, bytespool::ErrorCode::UnknownType);
            EXPECT_EQ(aError.mySeverity, bytespool::Severity::Recoverable);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(callbackCount, 2U);
    EXPECT_EQ(errorCount, 1U);
    EXPECT_EQ(summary.myFrames, 2U);
    EXPECT_EQ(summary.myBytesConsumed, input.size());
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::CompletedEof);
    EXPECT_EQ(summary.myErrors, 1U);
}

TEST(StreamReader, OnErrorCanStopAfterARecoverableError) {
    const auto input = concatenate({makeFrame({0xA1}), makeFrame({0xB1})});
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{4}};
    std::size_t callbackCount = 0;

    const auto summary = reader.run(
        [&](bytespool::Bytes, const bytespool::FrameInfo&) -> bytespool::FrameOutcome {
            ++callbackCount;
            return std::unexpected(bytespool::ErrorCode::UnknownType);
        },
        [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Stop; });

    EXPECT_EQ(callbackCount, 1U);
    EXPECT_EQ(summary.myFrames, 1U);
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::StoppedByUser);
    EXPECT_EQ(summary.myErrors, 1U);
}

TEST(StreamReader, FrameCallbackCanStopWithoutAnError) {
    const auto input = concatenate({makeFrame({0xA1}), makeFrame({0xB1})});
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{4}};

    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Stop;
        },
        [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Continue; });

    EXPECT_EQ(summary.myFrames, 1U);
    EXPECT_EQ(summary.myBytesConsumed, makeFrame({0xA1}).size());
    EXPECT_EQ(summary.myErrors, 0U);
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::StoppedByUser);
}

TEST(StreamReader, ConvertsFrameCallbackExceptionIntoFatalSummary) {
    const auto input = makeFrame({0xA1});
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{4}};

    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) -> bytespool::FrameOutcome {
            throw std::runtime_error("callback failed");
        },
        [](const bytespool::ErrorContext& aError) {
            EXPECT_EQ(aError.myCode, bytespool::ErrorCode::CallbackFailed);
            EXPECT_EQ(aError.mySeverity, bytespool::Severity::Fatal);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(summary.myFrames, 1U);
    EXPECT_EQ(summary.myBytesConsumed, input.size());
    EXPECT_EQ(summary.myErrors, 1U);
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::CallbackFailed);
}

TEST(StreamReader, SourceFailureIsReportedAndStopsTheRun) {
    bytespool::StreamReader<FailingSource, TestFramer> reader{
        FailingSource{}, TestFramer{}, bytespool::ReaderConfig{4}};

    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext& aError) {
            EXPECT_EQ(aError.myCode, bytespool::ErrorCode::SourceFailed);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::SourceFailed);
    EXPECT_EQ(summary.myErrors, 1U);
}

TEST(StreamReader, RejectsASourceThatReportsMoreBytesThanTheOutputSpan) {
    bytespool::StreamReader<InvalidSizeSource, TestFramer> reader{
        InvalidSizeSource{}, TestFramer{}, bytespool::ReaderConfig{4}};

    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext& aError) {
            EXPECT_EQ(aError.myCode, bytespool::ErrorCode::SourceFailed);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::SourceFailed);
    EXPECT_EQ(summary.myErrors, 1U);
}

TEST(StreamReader, ProcessesCompleteFramesBeforeALaterSourceFailure) {
    const auto frame = makeFrame({0xA1, 0xA2});
    bytespool::StreamReader<FailingAfterFrameSource, TestFramer> reader{
        FailingAfterFrameSource{frame}, TestFramer{}, bytespool::ReaderConfig{2}};
    std::size_t delivered = 0;

    const auto summary = reader.run(
        [&](bytespool::Bytes aFrame, const bytespool::FrameInfo&) {
            ++delivered;
            EXPECT_EQ(aFrame.size(), frame.size());
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext& aError) {
            EXPECT_EQ(aError.myCode, bytespool::ErrorCode::SourceFailed);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(delivered, 1U);
    EXPECT_EQ(summary.myFrames, 1U);
    EXPECT_EQ(summary.myBytesConsumed, frame.size());
    EXPECT_EQ(summary.myErrors, 1U);
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::SourceFailed);
}

TEST(StreamReader, RejectsChunkSizeThatWouldOverflowTheBufferLimit) {
    const std::vector<std::byte> input;
    EXPECT_THROW(
        (bytespool::StreamReader<bytespool::SpanSource, TestFramer>{
            bytespool::SpanSource{input}, TestFramer{},
            bytespool::ReaderConfig{std::numeric_limits<std::size_t>::max()}}),
        std::invalid_argument);
}

TEST(StreamReader, ContainsUnexpectedSourceException) {
    bytespool::StreamReader<ThrowingSource, TestFramer> reader{
        ThrowingSource{}, TestFramer{}, bytespool::ReaderConfig{4}};

    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext& aError) {
            EXPECT_EQ(aError.myCode, bytespool::ErrorCode::SourceFailed);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::SourceFailed);
    EXPECT_EQ(summary.myErrors, 1U);
}

TEST(StreamReader, AllowsOnErrorExceptionToPropagate) {
    const auto input = concatenate({makeFrame({0xA1}), makeFrame({0xB1})});
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{4}};

    EXPECT_THROW(
        (void)reader.run(
            [](bytespool::Bytes, const bytespool::FrameInfo&) -> bytespool::FrameOutcome {
                return std::unexpected(bytespool::ErrorCode::UnknownType);
            },
            [](const bytespool::ErrorContext&) -> bytespool::ErrorAction {
                throw std::runtime_error("error callback failed");
            }),
        std::runtime_error);
}

TEST(StreamReader, RejectsZeroChunkSize) {
    const std::vector<std::byte> input;

    EXPECT_THROW(
        (bytespool::StreamReader<bytespool::SpanSource, TestFramer>{
            bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{0}}),
        std::invalid_argument);
}
