#include <bytespool/FileSource.hpp>
#include <bytespool/LengthPrefixedFramer.hpp>
#include <bytespool/SpanSource.hpp>
#include <bytespool/StreamReader.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <numeric>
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
    bytespool::ReadResult read(bytespool::MutableBytes) noexcept {
        return std::unexpected(
            bytespool::SourceError{bytespool::SourceErrorCode::ReadFailed, 5});
    }
};

struct InvalidSizeSource {
    bytespool::ReadResult read(bytespool::MutableBytes aOutput) noexcept {
        return aOutput.size() + 1U;
    }
};

struct PartialThenFailSource {
    explicit PartialThenFailSource(std::vector<std::byte> aInput)
        : myInput(std::move(aInput)) {}

    bytespool::ReadResult read(bytespool::MutableBytes aOutput) noexcept {
        if (myDelivered) {
            return std::unexpected(
                bytespool::SourceError{bytespool::SourceErrorCode::ReadFailed, 5});
        }
        myDelivered = true;
        const std::size_t count = std::min(aOutput.size(), myInput.size());
        std::copy_n(myInput.begin(), count, aOutput.begin());
        return count;
    }

    std::vector<std::byte> myInput;
    bool myDelivered{false};
};

struct RandomChunkSource {
    explicit RandomChunkSource(bytespool::Bytes aInput, std::uint32_t aSeed)
        : myInput(aInput), myState(aSeed) {}

    bytespool::ReadResult read(bytespool::MutableBytes aOutput) noexcept {
        if (aOutput.empty()) {
            return std::unexpected(
                bytespool::SourceError{bytespool::SourceErrorCode::InvalidReadSize, 0});
        }
        if (myPosition == myInput.size()) {
            return std::size_t{0};
        }
        myState = myState * 1664525U + 1013904223U;
        const std::size_t randomLimit = 1U + static_cast<std::size_t>(myState % 17U);
        const std::size_t count = std::min(
            {aOutput.size(), myInput.size() - myPosition, randomLimit});
        std::copy_n(myInput.begin() + static_cast<std::ptrdiff_t>(myPosition),
                    count, aOutput.begin());
        myPosition += count;
        return count;
    }

    bytespool::Bytes myInput;
    std::size_t myPosition{0};
    std::uint32_t myState;
};

struct NeedMoreFramer {
    static constexpr std::size_t MaxFrameSize = 4;
    bytespool::FrameResult frame(bytespool::Bytes) const noexcept {
        return bytespool::FrameResult::needMore();
    }
};

struct LyingFramer {
    static constexpr std::size_t MaxFrameSize = 64;
    std::size_t myClaimedLength;

    bytespool::FrameResult frame(bytespool::Bytes aData) const noexcept {
        return aData.empty() ? bytespool::FrameResult::needMore()
                             : bytespool::FrameResult::complete(myClaimedLength);
    }
};

struct OversizedLyingFramer {
    static constexpr std::size_t MaxFrameSize = 4;
    bytespool::FrameResult frame(bytespool::Bytes aData) const noexcept {
        return aData.empty() ? bytespool::FrameResult::needMore()
                             : bytespool::FrameResult::complete(5);
    }
};

static_assert(bytespool::ByteSource<FailingSource>);
static_assert(bytespool::ByteSource<InvalidSizeSource>);
static_assert(bytespool::ByteSource<PartialThenFailSource>);
static_assert(bytespool::ByteSource<RandomChunkSource>);
static_assert(bytespool::FramerPolicy<NeedMoreFramer>);
static_assert(bytespool::FramerPolicy<LyingFramer>);
static_assert(bytespool::FramerPolicy<OversizedLyingFramer>);

struct Capture {
    std::vector<std::vector<std::byte>> myFrames;
    std::vector<bytespool::FrameInfo> myFrameInfo;
    std::vector<bytespool::ErrorContext> myErrors;
    bytespool::RunSummary mySummary;
};

bool sameSummary(const bytespool::RunSummary& aLeft,
                 const bytespool::RunSummary& aRight,
                 bool aCompareTrailingBytes = true) {
    const auto errorTotal = [](const bytespool::RunSummary& aSummary) {
        return std::accumulate(aSummary.myErrorsByCode.begin(),
                               aSummary.myErrorsByCode.end(), std::size_t{0});
    };
    const bool errorAccountingIsConsistent =
        aLeft.myErrors == errorTotal(aLeft) &&
        aRight.myErrors == errorTotal(aRight);
    const bool processingStateMatches =
        errorAccountingIsConsistent &&
        aLeft.myStatus == aRight.myStatus &&
        aLeft.myFrames == aRight.myFrames &&
        aLeft.myBytesConsumed == aRight.myBytesConsumed &&
        aLeft.myErrors == aRight.myErrors &&
        aLeft.myErrorsByCode == aRight.myErrorsByCode &&
        aLeft.mySourceError == aRight.mySourceError &&
        static_cast<bool>(aLeft.myCallbackException) ==
            static_cast<bool>(aRight.myCallbackException);

    // Peak capacity is a resource diagnostic and is expected to vary with chunk size.
    // Trailing bytes are also read-ahead dependent when processing stops before EOF.
    return processingStateMatches &&
           (!aCompareTrailingBytes ||
            aLeft.myTrailingBytes == aRight.myTrailingBytes);
}

bool sameCapture(const Capture& aLeft, const Capture& aRight,
                 bool aCompareTrailingBytes = true) {
    return aLeft.myFrames == aRight.myFrames &&
           aLeft.myFrameInfo == aRight.myFrameInfo &&
           aLeft.myErrors == aRight.myErrors &&
           sameSummary(aLeft.mySummary, aRight.mySummary, aCompareTrailingBytes);
}

Capture captureSpan(bytespool::Bytes aInput, std::size_t aChunkSize,
                    std::size_t aSourceMaxRead = std::numeric_limits<std::size_t>::max(),
                    std::size_t aRecoverableFailureFrame =
                        std::numeric_limits<std::size_t>::max()) {
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{aInput, aSourceMaxRead}, TestFramer{},
        bytespool::ReaderConfig{aChunkSize}};
    Capture capture;
    capture.mySummary = reader.run(
        [&](bytespool::Bytes aFrame, const bytespool::FrameInfo& aInfo)
            -> bytespool::FrameOutcome {
            capture.myFrames.emplace_back(aFrame.begin(), aFrame.end());
            capture.myFrameInfo.push_back(aInfo);
            if (aInfo.myIndex == aRecoverableFailureFrame) {
                return std::unexpected(bytespool::FrameFailure::UnknownType);
            }
            return bytespool::FrameAction::Continue;
        },
        [&](const bytespool::ErrorContext& aError) {
            capture.myErrors.push_back(aError);
            return bytespool::ErrorAction::Continue;
        });
    return capture;
}

TEST(StreamReader, ChunkInvarianceAcrossEveryChunkBoundary) {
    const auto input = concatenate({
        makeFrame({0x11}),
        makeFrame({0x22, 0x23, 0x24, 0x25, 0x26}),
        makeFrame({}),
        makeFrame({0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37}),
        makeFrame({0x41, 0x42}),
        makeFrame({0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59})});

    const Capture canonical = captureSpan(input, 1);
    for (std::size_t chunkSize = 1; chunkSize <= input.size() + 1; ++chunkSize) {
        const Capture actual = captureSpan(input, chunkSize);
        EXPECT_TRUE(sameCapture(actual, canonical)) << "chunk size: " << chunkSize;
    }
}

TEST(StreamReader, ChunkInvarianceIncludesRecoverableErrors) {
    const auto input = concatenate({
        makeFrame({0x10}), makeFrame({0x20, 0x21}),
        makeFrame({0x30, 0x31, 0x32}), makeFrame({0x40})});
    const Capture canonical = captureSpan(input, 1, 3, 1);

    for (std::size_t chunkSize = 1; chunkSize <= input.size() + 1; ++chunkSize) {
        const Capture actual = captureSpan(input, chunkSize, 5, 1);
        EXPECT_TRUE(sameCapture(actual, canonical)) << "chunk size: " << chunkSize;
    }
}

TEST(StreamReader, ChunkInvarianceIncludesTruncatedTail) {
    auto second = makeFrame({0xCC, 0xDD, 0xEE});
    second.pop_back();
    const auto input = concatenate({makeFrame({0xAA, 0xBB}), second});
    const Capture canonical = captureSpan(input, 1);

    for (std::size_t chunkSize = 1; chunkSize <= input.size() + 1; ++chunkSize) {
        EXPECT_TRUE(sameCapture(captureSpan(input, chunkSize), canonical))
            << "chunk size: " << chunkSize;
    }
}

TEST(StreamReader, ChunkInvarianceIncludesFramingErrorMidStream) {
    const auto good = makeFrame({0xAA});
    const std::vector<std::byte> bad{byte(0), byte(63), byte(0xBE), byte(0xEF)};
    const auto input = concatenate({good, bad});
    const Capture canonical = captureSpan(input, 1);

    for (std::size_t chunkSize = 1; chunkSize <= input.size() + 1; ++chunkSize) {
        // On a fatal framing error the number of already-read trailing bytes
        // depends on read-ahead, even though the processing outcome is invariant.
        EXPECT_TRUE(sameCapture(captureSpan(input, chunkSize), canonical, false))
            << "chunk size: " << chunkSize;
    }
}

TEST(StreamReader, SeededRandomReadSizesAreChunkInvariant) {
    const auto input = concatenate({
        makeFrame({0x01, 0x02}), makeFrame({0x03}),
        makeFrame({0x04, 0x05, 0x06, 0x07}), makeFrame({0x08, 0x09})});
    bytespool::StreamReader<RandomChunkSource, TestFramer> reader{
        RandomChunkSource{input, 0x5EEDU}, TestFramer{}, bytespool::ReaderConfig{31}};
    std::vector<std::vector<std::byte>> received;
    const auto summary = reader.run(
        [&](bytespool::Bytes aFrame, const bytespool::FrameInfo&) {
            received.emplace_back(aFrame.begin(), aFrame.end());
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Continue; });

    EXPECT_EQ(received, (std::vector<std::vector<std::byte>>{
        makeFrame({0x01, 0x02}), makeFrame({0x03}),
        makeFrame({0x04, 0x05, 0x06, 0x07}), makeFrame({0x08, 0x09})}));
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::CompletedEof);

    const Capture canonical = captureSpan(input, 31);
    EXPECT_EQ(received, canonical.myFrames);
    EXPECT_EQ(summary.myFrames, canonical.mySummary.myFrames);
    EXPECT_EQ(summary.myBytesConsumed, canonical.mySummary.myBytesConsumed);
    EXPECT_EQ(summary.myErrorsByCode, canonical.mySummary.myErrorsByCode);
    EXPECT_EQ(summary.myTrailingBytes, canonical.mySummary.myTrailingBytes);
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

TEST(StreamReader, StopsWithAccurateTrailingBytesWhenCallbackRequestsStop) {
    const auto first = makeFrame({0xA1});
    const auto second = makeFrame({0xB1, 0xB2});
    const auto third = makeFrame({0xC1});
    const auto input = concatenate({first, second, third});

    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{input.size()}};
    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Stop;
        },
        [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Continue; });

    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::StoppedByUser);
    EXPECT_EQ(summary.myFrames, 1U);
    EXPECT_EQ(summary.myBytesConsumed, first.size());
    EXPECT_EQ(summary.myTrailingBytes, second.size() + third.size());
}

TEST(StreamReader, StoresTheSourceErrorAndTrailingBytes) {
    const auto complete = makeFrame({0xAA});
    auto partial = makeFrame({0xBB, 0xCC});
    partial.pop_back();
    const auto input = concatenate({complete, partial});
    bytespool::StreamReader<PartialThenFailSource, TestFramer> reader{
        PartialThenFailSource{input}, TestFramer{},
        bytespool::ReaderConfig{input.size() + 1U}};

    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Continue; });

    ASSERT_TRUE(summary.mySourceError.has_value());
    EXPECT_EQ(summary.mySourceError->myCode, bytespool::SourceErrorCode::ReadFailed);
    EXPECT_EQ(summary.mySourceError->mySystemError, 5);
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::SourceFailed);
    EXPECT_EQ(summary.myFrames, 1U);
    EXPECT_EQ(summary.myTrailingBytes, partial.size());
}

TEST(StreamReader, ReportsIncompleteHeaderAndPartialPayloadAtEof) {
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
    EXPECT_EQ(summary.myErrorsByCode[
        static_cast<std::size_t>(bytespool::ErrorCode::TruncatedFrame)], 1U);
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_EQ(errors[0], (bytespool::ErrorContext{
        bytespool::ErrorCode::TruncatedFrame, 0, 0}));
}

TEST(StreamReader, RetainsTrailingBytesAfterFramingError) {
    const std::vector<std::byte> invalid{byte(0), byte(63), byte(0xAA), byte(0xBB)};
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{invalid}, TestFramer{}, bytespool::ReaderConfig{invalid.size()}};

    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Stop; });

    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::StoppedByFramingError);
    EXPECT_EQ(summary.myTrailingBytes, invalid.size());
    EXPECT_EQ(summary.myErrors, 1U);
}

TEST(StreamReader, ContinuesAfterRecoverableOnFrameError) {
    const auto first = makeFrame({0xA1});
    const auto second = makeFrame({0xB1, 0xB2});
    const auto input = concatenate({first, second});
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{input.size()}};
    std::size_t callbackCount = 0;
    std::vector<bytespool::ErrorContext> errors;

    const auto summary = reader.run(
        [&](bytespool::Bytes, const bytespool::FrameInfo&) -> bytespool::FrameOutcome {
            ++callbackCount;
            if (callbackCount == 1) {
                return std::unexpected(bytespool::FrameFailure::UnknownType);
            }
            return bytespool::FrameAction::Continue;
        },
        [&](const bytespool::ErrorContext& aError) {
            errors.push_back(aError);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(callbackCount, 2U);
    ASSERT_EQ(errors.size(), 1U);
    EXPECT_EQ(errors[0].myCode, bytespool::ErrorCode::UnknownType);
    EXPECT_EQ(errors[0].myByteOffset, 0U);
    EXPECT_EQ(errors[0].myFrameIndex, 0U);
    EXPECT_EQ(summary.myFrames, 2U);
    EXPECT_EQ(summary.myBytesConsumed, input.size());
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::CompletedEof);
    EXPECT_EQ(summary.myErrors, 1U);
}

TEST(StreamReader, OnErrorCanStopAfterARecoverableError) {
    const auto input = concatenate({makeFrame({0xA1}), makeFrame({0xB1})});
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{input.size()}};
    std::size_t callbackCount = 0;

    const auto summary = reader.run(
        [&](bytespool::Bytes, const bytespool::FrameInfo&) -> bytespool::FrameOutcome {
            ++callbackCount;
            return std::unexpected(bytespool::FrameFailure::UnknownType);
        },
        [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Stop; });

    EXPECT_EQ(callbackCount, 1U);
    EXPECT_EQ(summary.myFrames, 1U);
    EXPECT_EQ(summary.myTrailingBytes, makeFrame({0xB1}).size());
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::StoppedByUser);
    EXPECT_EQ(summary.myErrors, 1U);
}

TEST(StreamReader, CapturesCallbackExceptionAndLeavesUnreadBytesAccounted) {
    const auto first = makeFrame({0xA1});
    const auto second = makeFrame({0xB1});
    const auto input = concatenate({first, second});
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{input.size()}};

    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) -> bytespool::FrameOutcome {
            throw std::runtime_error("callback failed");
        },
        [](const bytespool::ErrorContext& aError) {
            EXPECT_EQ(aError.myCode, bytespool::ErrorCode::CallbackFailed);
            EXPECT_EQ(aError.myByteOffset, 0U);
            EXPECT_EQ(aError.myFrameIndex, 0U);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::CallbackFailed);
    EXPECT_TRUE(summary.myCallbackException);
    EXPECT_EQ(summary.myFrames, 1U);
    EXPECT_EQ(summary.myTrailingBytes, second.size());
    try {
        std::rethrow_exception(summary.myCallbackException);
    } catch (const std::runtime_error& error) {
        EXPECT_STREQ(error.what(), "callback failed");
    }
}

TEST(StreamReader, ReportsSourceFailureWithNoBufferedData) {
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

    ASSERT_TRUE(summary.mySourceError.has_value());
    EXPECT_EQ(summary.mySourceError->mySystemError, 5);
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::SourceFailed);
    EXPECT_EQ(summary.myTrailingBytes, 0U);
    EXPECT_EQ(summary.myErrors, 1U);
}

TEST(StreamReader, ConvertsInvalidSourceReadSizeToSourceError) {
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

    ASSERT_TRUE(summary.mySourceError.has_value());
    EXPECT_EQ(summary.mySourceError->myCode,
              bytespool::SourceErrorCode::InvalidReadSize);
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::SourceFailed);
}

TEST(StreamReader, ReportsLimitExceededWhenAFramerNeverConsumesInput) {
    const std::vector<std::byte> input(20, byte(0xAA));
    bytespool::StreamReader<bytespool::SpanSource, NeedMoreFramer> reader{
        bytespool::SpanSource{input}, NeedMoreFramer{}, bytespool::ReaderConfig{2}};
    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext& aError) {
            EXPECT_EQ(aError.myCode, bytespool::ErrorCode::LimitExceeded);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::LimitExceeded);
    EXPECT_EQ(summary.myTrailingBytes, 6U);
    EXPECT_LE(summary.myPeakBufferCapacity, 6U);
}

TEST(StreamReader, RejectsAFramerThatReportsAZeroLengthFrame) {
    const std::vector<std::byte> input{byte(1)};
    bytespool::StreamReader<bytespool::SpanSource, LyingFramer> reader{
        bytespool::SpanSource{input}, LyingFramer{0}, bytespool::ReaderConfig{1}};
    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext& aError) {
            EXPECT_EQ(aError.myCode, bytespool::ErrorCode::InvalidFramerResult);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::StoppedByFramingError);
    EXPECT_EQ(summary.myTrailingBytes, 1U);
}

TEST(StreamReader, RejectsAFramerThatClaimsMoreBytesThanAreAvailable) {
    const std::vector<std::byte> input{byte(1), byte(2)};
    bytespool::StreamReader<bytespool::SpanSource, LyingFramer> reader{
        bytespool::SpanSource{input}, LyingFramer{4}, bytespool::ReaderConfig{2}};
    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext& aError) {
            EXPECT_EQ(aError.myCode, bytespool::ErrorCode::InvalidFramerResult);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::StoppedByFramingError);
    EXPECT_EQ(summary.myTrailingBytes, input.size());
}

TEST(StreamReader, RejectsAFramerThatClaimsMoreThanItsMaximum) {
    const std::vector<std::byte> input(5, byte(1));
    bytespool::StreamReader<bytespool::SpanSource, OversizedLyingFramer> reader{
        bytespool::SpanSource{input}, OversizedLyingFramer{}, bytespool::ReaderConfig{5}};
    const auto summary = reader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext& aError) {
            EXPECT_EQ(aError.myCode, bytespool::ErrorCode::InvalidFramerResult);
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::StoppedByFramingError);
    EXPECT_EQ(summary.myTrailingBytes, input.size());
}

TEST(StreamReader, RunIsSingleUse) {
    const auto input = makeFrame({0xA1});
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{4}};
    const auto onFrame = [](bytespool::Bytes, const bytespool::FrameInfo&) {
        return bytespool::FrameAction::Continue;
    };
    const auto onError = [](const bytespool::ErrorContext&) {
        return bytespool::ErrorAction::Continue;
    };

    EXPECT_EQ(reader.run(onFrame, onError).myStatus,
              bytespool::RunStatus::CompletedEof);
    EXPECT_THROW((void)reader.run(onFrame, onError), std::logic_error);
}

TEST(StreamReader, AllowsOnErrorExceptionToPropagate) {
    const auto input = makeFrame({0xA1});
    bytespool::StreamReader<bytespool::SpanSource, TestFramer> reader{
        bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{4}};

    EXPECT_THROW(
        (void)reader.run(
            [](bytespool::Bytes, const bytespool::FrameInfo&) -> bytespool::FrameOutcome {
                return std::unexpected(bytespool::FrameFailure::UnknownType);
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
            return bytespool::ErrorAction::Continue;
        });

    EXPECT_EQ(errorCalls, 1U);
    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::StoppedByFramingError);
    EXPECT_EQ(summary.myFrames, 0U);
    EXPECT_EQ(summary.myBytesConsumed, 0U);
    EXPECT_EQ(summary.myErrors, 1U);
}

}  // namespace
