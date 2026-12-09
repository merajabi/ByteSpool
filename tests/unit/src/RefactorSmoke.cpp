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

namespace {
using LengthField = bytespool::Field<std::uint16_t, 0>;
using Framer = bytespool::LengthPrefixedFramer<LengthField, 2, 64, bytespool::LengthMeaning::PayloadOnly>;

std::vector<std::byte> makeFrame(std::initializer_list<unsigned int> payload) {
    std::vector<std::byte> result;
    const auto length = static_cast<std::uint16_t>(payload.size());
    result.push_back(static_cast<std::byte>(length >> 8U));
    result.push_back(static_cast<std::byte>(length & 0xFFU));
    for (unsigned int value : payload) result.push_back(static_cast<std::byte>(value));
    return result;
}

struct NeedMoreFramer {
    static constexpr std::size_t MaxFrameSize = 4;
    bytespool::FrameResult frame(bytespool::Bytes) const noexcept {
        return bytespool::FrameResult::needMore();
    }
};

struct InvalidFramer {
    static constexpr std::size_t MaxFrameSize = 64;
    bytespool::FrameResult frame(bytespool::Bytes aData) const noexcept {
        return aData.empty() ? bytespool::FrameResult::needMore()
                             : bytespool::FrameResult::complete(0);
    }
};

}  // namespace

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
