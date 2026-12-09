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

/**
 * @file StreamReaderTest.cpp
 * @brief End-to-end tests for StreamReader: the source -> buffer -> framer -> callback loop.
 *
 * @details The fixture drives real readers over deliberately hostile inputs:
 *          every chunk boundary, seeded random read sizes, failing and
 *          misbehaving sources, lying framers, truncated tails, and fatal
 *          framing errors. Each test asserts on the returned RunSummary, which
 *          is the reader's complete observable result.
 *
 * @par The invariant these tests exist to protect
 * RunSummary plus the sequence of delivered frames must be a function of the
 * input bytes alone - never of how those bytes happened to be split into reads.
 * Read-ahead may change myPeakBufferCapacity and, on fatal errors, the exact
 * trailing byte count; nothing else may vary.
 */

namespace {

/**
 * @brief Converts an integer literal to std::byte for test fixtures.
 * @param[in] aValue Byte value in the 0..255 range.
 * @return Corresponding std::byte.
 */
std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

using LengthField = bytespool::Field<std::uint16_t, 0>;
using TestFramer = bytespool::LengthPrefixedFramer<
    LengthField, 2, 64, bytespool::LengthMeaning::PayloadOnly>;

/**
 * @brief Builds one length-prefixed frame from a payload literal.
 * @param[in] aPayload Payload bytes.
 * @return Frame bytes: a two-byte big-endian payload length followed by the payload.
 * @note Length semantics match TestFramer (LengthMeaning::PayloadOnly).
 */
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

/**
 * @brief Concatenates frames into one stream image.
 * @param[in] aFrames Frame byte vectors in delivery order.
 * @return Single vector holding the frames back to back.
 */
std::vector<std::byte> concatenate(
    const std::vector<std::vector<std::byte>>& aFrames) {
    std::vector<std::byte> result;
    for (const auto& frame : aFrames) {
        result.insert(result.end(), frame.begin(), frame.end());
    }
    return result;
}

/**
 * @brief Source whose read always fails, to pin the SourceFailed path.
 */
struct FailingSource {
    bytespool::ReadResult read(bytespool::MutableBytes) noexcept {
        return std::unexpected(
            bytespool::SourceError{bytespool::SourceErrorCode::ReadFailed, 5});
    }
};

/**
 * @brief Source that reports more bytes than the output span can hold.
 * @details Exercises the reader's validation of the count returned by a source.
 */
struct InvalidSizeSource {
    bytespool::ReadResult read(bytespool::MutableBytes aOutput) noexcept {
        return aOutput.size() + 1U;
    }
};

/**
 * @brief Source that delivers its buffer once, then fails on every later read.
 * @details Produces "data followed by error" so the reader must account for
 *          already-buffered bytes and a truncated tail at the same time.
 */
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

/**
 * @brief Source that returns a deterministic pseudo-random number of bytes per read.
 * @details Uses a 32-bit LCG (a = 1664525, c = 1013904223) seeded by the caller,
 *          then limits each read to 1..17 bytes. Determinism keeps failures
 *          reproducible from the seed alone.
 */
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

/**
 * @brief Framer that always reports NeedMore, consuming nothing.
 * @details Drives the reader into buffer growth until the cap and then into
 *          ErrorCode::LimitExceeded.
 */
struct NeedMoreFramer {
    static constexpr std::size_t MaxFrameSize = 4;
    bytespool::FrameResult frame(bytespool::Bytes) const noexcept {
        return bytespool::FrameResult::needMore();
    }
};

/**
 * @brief Framer that reports a caller-chosen length regardless of the data.
 * @details Used with 0 (zero-length frame) and with a length above the buffered
 *          bytes to exercise InvalidFramerResult.
 */
struct LyingFramer {
    static constexpr std::size_t MaxFrameSize = 64;
    std::size_t myClaimedLength;

    bytespool::FrameResult frame(bytespool::Bytes aData) const noexcept {
        return aData.empty() ? bytespool::FrameResult::needMore()
                             : bytespool::FrameResult::complete(myClaimedLength);
    }
};

/**
 * @brief Framer claiming a length above its own MaxFrameSize.
 * @details Validates that the reader enforces the framer's declared cap, not
 *          just the available byte count.
 */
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

/**
 * @brief Everything a run produced: frames, frame info, errors, and summary.
 */
struct Capture {
    std::vector<std::vector<std::byte>> myFrames;
    std::vector<bytespool::FrameInfo> myFrameInfo;
    std::vector<bytespool::ErrorContext> myErrors;
    bytespool::RunSummary mySummary;
};

/**
 * @brief Compares two run summaries, optionally ignoring the trailing byte count.
 * @param[in] aLeft First summary.
 * @param[in] aRight Second summary.
 * @param[in] aCompareTrailingBytes When false, trailing bytes are ignored
 *            because a fatal error stops at a read-ahead-dependent point.
 * @return true when the observable processing state matches.
 * @note myPeakBufferCapacity is deliberately not compared: it is a resource
 *       diagnostic and legitimately varies with chunk size.
 */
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

/**
 * @brief Compares two captures frame-for-frame, error-for-error, and summary-for-summary.
 * @param[in] aLeft First capture.
 * @param[in] aRight Second capture.
 * @param[in] aCompareTrailingBytes Forwarded to sameSummary.
 * @return true when the two runs are equivalent.
 */
bool sameCapture(const Capture& aLeft, const Capture& aRight,
                 bool aCompareTrailingBytes = true) {
    return aLeft.myFrames == aRight.myFrames &&
           aLeft.myFrameInfo == aRight.myFrameInfo &&
           aLeft.myErrors == aRight.myErrors &&
           sameSummary(aLeft.mySummary, aRight.mySummary, aCompareTrailingBytes);
}

/**
 * @brief Runs one reader over a span with a fixed chunk size and records everything.
 * @param[in] aInput Raw stream bytes.
 * @param[in] aChunkSize Reader chunk size (buffer growth unit).
 * @param[in] aSourceMaxRead Optional per-read cap for SpanSource.
 * @param[in] aRecoverableFailureFrame Frame index whose callback returns
 *            FrameFailure::UnknownType, or max() to fail no frame.
 * @return Capture holding the delivered frames, frame info, errors, and summary.
 * @note The onError callback always returns ErrorAction::Continue here, so the
 *       reader's own fatal-error classification is what stops the run.
 */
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

/**
 * @test
 * @brief The same stream produces identical results for every chunk size.
 *
 * @details Arrange: six frames of varying payload sizes (including empty and a
 *          nine-byte payload) concatenated. Act: run once with chunk size 1 as
 *          the canonical result, then with every chunk size up to input+1.
 *          Assert: every capture matches the canonical one.
 *
 * @par Why this matters
 * Chunk size is an internal performance knob. If it changes which frames are
 * delivered, a user-visible result depends on I/O timing - the classic source of
 * unreproducible framing bugs.
 */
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

/**
 * @test
 * @brief Chunk size does not change error accounting for a recoverable frame failure.
 *
 * @details Arrange: four frames; the callback fails frame 1 with
 *          FrameFailure::UnknownType. Act: run across all chunk sizes and
 *          per-read caps of 3 and 5. Assert: all captures match the canonical.
 *
 * @par Why this matters
 * Error offsets and counts are diagnostics users act on; they must not drift
 * with buffering.
 */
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

/**
 * @test
 * @brief A truncated final frame reports the same result at every chunk size.
 *
 * @details Arrange: one complete frame followed by a frame with its last byte
 *          removed. Act: run across all chunk sizes. Assert: all captures match.
 *
 * @par Why this matters
 * Truncation is detected only at EOF, which is exactly where read-ahead differs
 * most between chunk sizes.
 */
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

/**
 * @test
 * @brief A fatal framing error mid-stream yields the same processing outcome
 *        at every chunk size.
 *
 * @details Arrange: one good frame followed by a header declaring 63 bytes,
 *          above the framer's cap. Act: run across all chunk sizes. Assert: all
 *          captures match, ignoring the trailing byte count.
 *
 * @par Why this matters
 * A fatal error stops mid-buffer, so the number of already-read bytes legitimately
 * depends on read-ahead. Pinning the outcome while allowing that one difference
 * is the only correct assertion.
 */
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

/**
 * @test
 * @brief A source that returns random-sized reads yields the same frames as a
 *        fixed-chunk run.
 *
 * @details Arrange: four frames read through RandomChunkSource seeded with
 *          0x5EED. Act: run. Assert: frames, status, bytes consumed, error
 *          counts and trailing bytes all equal the canonical fixed-chunk run.
 *
 * @par Why this matters
 * Real files and sockets return arbitrary short reads; this is the closest test
 * to production I/O behaviour.
 */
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

/**
 * @test
 * @brief A frame larger than the chunk size grows the buffer instead of failing.
 *
 * @details Arrange: a 52-byte frame (2-byte header, 50-byte payload) read with
 *          chunk size 1. Act: run. Assert: one 52-byte frame delivered, status
 *          CompletedEof, 52 bytes consumed.
 *
 * @par Why this matters
 * The chunk size is a growth unit, not a frame limit; conflating them would
 * reject any message larger than the tuning parameter.
 */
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

/**
 * @test
 * @brief A callback Stop ends the run with exact consumable accounting.
 *
 * @details Arrange: three frames read with a chunk covering the whole input.
 *          Act: callback returns Stop immediately. Assert: StoppedByUser, one
 *          frame, bytes consumed equal the first frame, trailing bytes equal the
 *          remaining two frames.
 *
 * @par Why this matters
 * Callers use trailing bytes to resume a stream later; an off-by-read-ahead
 * error here silently drops or re-delivers data on resume.
 */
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

/**
 * @test
 * @brief A source failure surfaces the source error and preserves the truncated tail.
 *
 * @details Arrange: one complete frame plus a frame missing its last byte, from
 *          a source that fails on its second read. Act: run. Assert: status
 *          SourceFailed, source error ReadFailed with system error 5, one frame
 *          delivered, trailing bytes equal the partial frame.
 *
 * @par Why this matters
 * Both facts are needed for diagnosis: what failed at the transport, and how
 * much already-buffered data was abandoned.
 */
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

/**
 * @test
 * @brief A single leftover byte at EOF is reported as TruncatedFrame.
 *
 * @details Arrange: a one-byte input (incomplete header). Act: run. Assert:
 *          CompletedWithTrailingBytes, one trailing byte, one error with code
 *          TruncatedFrame at offset 0 and frame index 0.
 *
 * @par Why this matters
 * Leftover bytes must be reported, not silently discarded; silent loss is
 * indistinguishable from a framing bug at the call site.
 */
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

/**
 * @test
 * @brief A framing error keeps the whole frame as trailing bytes when onError stops.
 *
 * @details Arrange: a header declaring 63 bytes (over the cap). Act: onError
 *          returns Stop. Assert: StoppedByFramingError, trailing bytes equal the
 *          entire input, one error recorded.
 *
 * @par Why this matters
 * Nothing was consumed, so the caller must still see all the bytes to re-sync on
 * a new framing configuration.
 */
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

/**
 * @test
 * @brief A recoverable frame failure is reported and the loop continues.
 *
 * @details Arrange: two frames; the first callback returns
 *          FrameFailure::UnknownType. Act: run with onError Continue. Assert:
 *          both frames delivered, one error UnknownType at offset 0 frame 0,
 *          status CompletedEof.
 *
 * @par Why this matters
 * An unknown message type must skip one frame, not kill the connection.
 */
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

/**
 * @test
 * @brief onError can veto continuation after a recoverable frame failure.
 *
 * @details Arrange: two frames, callback always fails. Act: onError returns
 *          Stop. Assert: one callback, one frame counted, StoppedByUser,
 *          trailing bytes equal the second frame.
 *
 * @par Why this matters
 * Stop must be honoured immediately after the error, with no extra frame
 * consumed by the loop.
 */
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

/**
 * @test
 * @brief A throwing frame callback is caught, reported, and preserved.
 *
 * @details Arrange: two frames; the callback throws std::runtime_error.
 *          Act: run. Assert: status CallbackFailed, the exception is retained
 *          and rethrows with the original message, one frame counted, trailing
 *          bytes equal the second frame, and onError saw CallbackFailed.
 *
 * @par Why this matters
 * Handler exceptions must not escape run() as an unordered unwind, but the
 * original exception must remain available - losing it would erase the only
 * diagnostic for the failure.
 */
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

/**
 * @test
 * @brief A source failure on the very first read reports SourceFailed with no data.
 *
 * @details Arrange: a source whose read always fails with system error 5. Act:
 *          run. Assert: SourceFailed, source error present, zero trailing bytes,
 *          one error.
 *
 * @par Why this matters
 * The degenerate case must be distinguishable from "empty stream"; here the
 * stream's state is unknown rather than finished.
 */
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

/**
 * @test
 * @brief A source returning more bytes than the span holds becomes SourceFailed.
 *
 * @details Arrange: a source returning output.size() + 1. Act: run. Assert:
 *          SourceFailed with SourceErrorCode::InvalidReadSize.
 *
 * @par Why this matters
 * A violating source must not be allowed to corrupt the buffer's position
 * accounting; the reader converts the contract breach into a source error.
 */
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

/**
 * @test
 * @brief A framer that never consumes input terminates with LimitExceeded
 *        instead of looping.
 *
 * @details Arrange: 20 bytes, chunk size 2, framer with MaxFrameSize 4 that
 *          always returns NeedMore. Act: run. Assert: status LimitExceeded, six
 *          trailing bytes, peak capacity at most 6.
 *
 * @par Why this matters
 * Without the cap this is an infinite loop; the test pins both the termination
 * and the fact that growth stops at the framer's declared maximum plus header
 * slack.
 */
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

/**
 * @test
 * @brief A zero-length frame is InvalidFramerResult, not an infinite loop.
 *
 * @details Arrange: one input byte with a framer claiming length 0. Act: run.
 *          Assert: StoppedByFramingError, one trailing byte, error
 *          InvalidFramerResult.
 *
 * @par Why this matters
 * A zero length consumes nothing and would spin forever; the reader treats it as
 * a broken framer contract.
 */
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

/**
 * @test
 * @brief A length beyond the buffered bytes is InvalidFramerResult.
 *
 * @details Arrange: two input bytes with a framer claiming length 4. Act: run.
 *          Assert: StoppedByFramingError, all bytes retained as trailing.
 *
 * @par Why this matters
 * Handing a frame view longer than the buffer would be an out-of-bounds read;
 * the check is a safety boundary, not a nicety.
 */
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

/**
 * @test
 * @brief A length above the framer's own MaxFrameSize is InvalidFramerResult.
 *
 * @details Arrange: five bytes with a framer claiming 5 while declaring
 *          MaxFrameSize 4. Act: run. Assert: StoppedByFramingError, all bytes
 *          trailing, error InvalidFramerResult.
 *
 * @par Why this matters
 * Enforces the framer's declared cap independently of availability, so a buggy
 * framer cannot hand out frames larger than the buffer was sized for.
 */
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

/**
 * @test
 * @brief A reader cannot be run twice.
 *
 * @details Arrange: one valid frame. Act: run once, then again. Assert: first
 *          run completes at EOF, second throws std::logic_error.
 *
 * @par Why this matters
 * The source is consumed and positions are advanced; re-running would silently
 * produce a different result than the caller expects from a "start over".
 */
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

/**
 * @test
 * @brief An exception thrown by onError escapes run() unchanged.
 *
 * @details Arrange: a callback failure plus an onError that throws. Act: run.
 *          Assert: std::runtime_error propagates out of run().
 *
 * @par Why this matters
 * Asymmetry is deliberate: frame-callback exceptions are caught because they are
 * per-frame and recoverable; a failing error handler leaves no reporting channel,
 * so propagating is the honest behaviour.
 */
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

/**
 * @test
 * @brief A zero chunk size is rejected at construction.
 *
 * @details Arrange: none. Act: construct with ReaderConfig{0}. Assert:
 *          std::invalid_argument.
 *
 * @par Why this matters
 * A zero growth unit would make no progress on every read; failing at
 * construction beats a hang on first use.
 */
TEST(StreamReader, RejectsZeroChunkSize) {
    const std::vector<std::byte> input;
    EXPECT_THROW(
        (bytespool::StreamReader<bytespool::SpanSource, TestFramer>{
            bytespool::SpanSource{input}, TestFramer{}, bytespool::ReaderConfig{0}}),
        std::invalid_argument);
}

/**
 * @test
 * @brief FileSource drives the identical reader path with no special casing.
 *
 * @details Arrange: two frames written to a temp binary file. Act: read with
 *          chunk size 7. Assert: the same frames are delivered and the byte
 *          count matches.
 *
 * @par Why this matters
 * Proves the reader is source-agnostic; a chunk size coprime to the frame sizes
 * forces frames to straddle reads.
 */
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

/**
 * @test
 * @brief An empty stream completes cleanly with no frames and no errors.
 *
 * @details Arrange: no input bytes. Act: run. Assert: CompletedEof, zero
 *          frames, zero errors.
 *
 * @par Why this matters
 * Distinguishes a legitimately empty stream from a truncated one.
 */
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

/**
 * @test
 * @brief A fatal framing error stops the loop even when onError says Continue.
 *
 * @details Arrange: a header declaring 63 payload bytes against a 62-byte
 *          maximum. Act: onError returns Continue. Assert: onError called once,
 *          status StoppedByFramingError, zero frames, zero bytes consumed, one
 *          error.
 *
 * @par Why this matters
 * Fatal errors are inherently unrecoverable - the stream cannot be re-synced -
 * so the handler cannot override them; only recoverable per-frame failures are
 * subject to Continue.
 */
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
