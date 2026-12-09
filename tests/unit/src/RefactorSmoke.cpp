#include <bytespool/Endian.hpp>
#include <bytespool/Field.hpp>
#include <bytespool/FileSource.hpp>
#include <bytespool/FieldCodec.hpp>
#include <bytespool/LengthPrefixedFramer.hpp>
#include <bytespool/MessageView.hpp>
#include <bytespool/Source.hpp>
#include <bytespool/SpanSource.hpp>
#include <bytespool/StreamBuffer.hpp>
#include <bytespool/StreamReader.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

/**
 * @file RefactorSmoke.cpp
 * @brief Gtest suite replacing the old hand-written REFACTOR_SMOKE main().
 *
 * @details The old harness used a bare main with #undef NDEBUG to bypass
 *          NDDEBUG assertions. The gtest suite keeps the same coverage, works
 *          with assertions enabled, and reports per-check failures.
 *
 * @par What it covers
 * - Interface contract assertions (ByteSource/FramerPolicy over every concrete
 *   source and framer type).
 * - A full StreamReader run over two frames with a 2-byte source cap and 3-byte
 *   chunk size.
 * - The zero-length/zero-consume framer contract (InvalidFramerResult) and that
 *   it stops the run with the byte retained.
 * - StreamBuffer: reserve, commit, partial consume, and a reservation that is
 *   cancelled after a failed re-reservation.
 * - MessageView over a mixed layout (length field + fixed-char text) with
 *   trailing spaces trimmed.
 * - That run() is single-use and throws std::logic_error on the second call.
 */

namespace {
using LengthField = bytespool::Field<std::uint16_t, 0>;
using Framer = bytespool::LengthPrefixedFramer<LengthField, 2, 64, bytespool::LengthMeaning::PayloadOnly>;

/**
 * @brief Builds one big-endian length-prefixed frame from a payload literal.
 * @param[in] payload Payload bytes.
 * @return Frame bytes: two-byte length followed by the payload.
 */
std::vector<std::byte> makeFrame(std::initializer_list<unsigned int> payload) {
    std::vector<std::byte> result;
    const auto length = static_cast<std::uint16_t>(payload.size());
    result.push_back(static_cast<std::byte>(length >> 8U));
    result.push_back(static_cast<std::byte>(length & 0xFFU));
    for (unsigned int value : payload) result.push_back(static_cast<std::byte>(value));
    return result;
}

/**
 * @brief Framer that always reports NeedMore with a 4-byte frame cap.
 */
struct NeedMoreFramer {
    static constexpr std::size_t MaxFrameSize = 4;
    bytespool::FrameResult frame(bytespool::Bytes) const noexcept {
        return bytespool::FrameResult::needMore();
    }
};

/**
 * @brief Framer that reports length 0 for any non-empty buffer.
 * @details Validates the reader's rejection of a zero-length frame.
 */
struct InvalidFramer {
    static constexpr std::size_t MaxFrameSize = 64;
    bytespool::FrameResult frame(bytespool::Bytes aData) const noexcept {
        return aData.empty() ? bytespool::FrameResult::needMore()
                             : bytespool::FrameResult::complete(0);
    }
};

}  // namespace

/**
 * @test
 * @brief End-to-end pipeline smoke test: frames, buffer reuse, message decoding, single use.
 *
 * @details Arrange: two frames (2 and 1 bytes) in a span, a framer with a 64-byte
 *          cap, a 2-byte source cap and 3-byte chunk; a framer returning length
 *          0; a 4/8-byte StreamBuffer; and a 6-byte message for a layout of a
 *          length field plus a 4-byte CharField.
 * Act: run the reader, exercise the invalid framer, reserve/commit/consume/
 * cancel on the buffer, create and read the message view, then run the reader
 * again inside a try block.
 * Assert: CompletedEof with both frames and the full byte count, zero trailing
 * bytes; the invalid framer yields StoppedByFramingError with 1 trailing byte and
 * an InvalidFramerResult error; the buffer retains the single byte BB after the
 * operations; the message view reads 2 and "AB"; the second run throws
 * std::logic_error.
 *
 * @par Why this matters
 * This is the cheapest end-to-end check that the public headers and types still
 * compose after a refactor. It also replaces the removed REFACTOR_SMOKE main(),
 * which used #undef NDEBUG and so silently disabled assertions.
 */
TEST(RefactorSmoke, Smoke) {
    static_assert(bytespool::ByteSource<bytespool::SpanSource>);
    static_assert(bytespool::ByteSource<bytespool::FileSource>);
    static_assert(bytespool::FramerPolicy<Framer>);
    static_assert(bytespool::FramerPolicy<NeedMoreFramer>);
    static_assert(bytespool::FramerPolicy<InvalidFramer>);

    const auto first = makeFrame({0x11, 0x12});
    const auto second = makeFrame({0x21});
    std::vector<std::byte> input = first;
    input.insert(input.end(), second.begin(), second.end());

    bytespool::StreamReader<bytespool::SpanSource, Framer> reader{
        bytespool::SpanSource{input, 2}, Framer{}, bytespool::ReaderConfig{3}};
    std::size_t received = 0;
    const auto summary = reader.run(
        [&received](bytespool::Bytes, const bytespool::FrameInfo&) {
            ++received;
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Continue; });

    EXPECT_EQ(summary.myStatus, bytespool::RunStatus::CompletedEof);
    EXPECT_EQ(received, 2U);
    EXPECT_EQ(summary.myFrames, 2U);
    EXPECT_EQ(summary.myBytesConsumed, input.size());
    EXPECT_EQ(summary.myTrailingBytes, 0U);

    const std::vector<std::byte> badInput{std::byte{1}};
    bytespool::StreamReader<bytespool::SpanSource, InvalidFramer> invalidReader{
        bytespool::SpanSource{badInput}, InvalidFramer{}, bytespool::ReaderConfig{1}};
    const auto invalidSummary = invalidReader.run(
        [](bytespool::Bytes, const bytespool::FrameInfo&) {
            return bytespool::FrameAction::Continue;
        },
        [](const bytespool::ErrorContext& error) {
            EXPECT_EQ(error.myCode, bytespool::ErrorCode::InvalidFramerResult);
            return bytespool::ErrorAction::Continue;
        });
    EXPECT_EQ(invalidSummary.myStatus, bytespool::RunStatus::StoppedByFramingError);
    EXPECT_EQ(invalidSummary.myTrailingBytes, 1U);

    bytespool::StreamBuffer buffer{4, 8};
    auto writable = buffer.prepareWrite(2);
    ASSERT_TRUE(writable.has_value());
    (*writable)[0] = std::byte{0xAA};
    (*writable)[1] = std::byte{0xBB};
    buffer.commit(2);
    buffer.consume(1);
    auto reservation = buffer.prepareWrite(4);
    ASSERT_TRUE(reservation.has_value());
    buffer.cancelWrite();
    EXPECT_EQ(buffer.size(), 1U);
    EXPECT_EQ(buffer.readable()[0], std::byte{0xBB});

    using Text = bytespool::CharField<2, 4>;
    using Layout = bytespool::Layout<LengthField, Text>;
    const std::array message{
        std::byte{0}, std::byte{2}, std::byte{'A'}, std::byte{'B'},
        std::byte{' '}, std::byte{' '}};
    auto view = bytespool::MessageView<Layout>::create(message);
    ASSERT_TRUE(view.has_value());
    EXPECT_EQ(view->get<LengthField>(), 2U);
    EXPECT_EQ(view->get<Text>(), "AB");

    bool secondRunRejected = false;
    try {
        static_cast<void>(reader.run(
            [](bytespool::Bytes, const bytespool::FrameInfo&) {
                return bytespool::FrameAction::Continue;
            },
            [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Continue; }));
    } catch (const std::logic_error&) {
        secondRunRejected = true;
    }
    EXPECT_TRUE(secondRunRejected);
}
