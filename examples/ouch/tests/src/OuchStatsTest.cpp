#include "MessageStats.hpp"
#include "OuchLayouts.hpp"
#include "OuchPacketHandler.hpp"
#include "StatsHandlers.hpp"
#include "StatsReporter.hpp"

#include <bytespool/MessageView.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace {

std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

std::vector<std::byte> makeMessage(char aType, std::size_t aSize = 4) {
    std::vector<std::byte> message(aSize, byte(0));
    const std::size_t payloadSize = aSize - 2;
    message[0] = byte(static_cast<unsigned int>((payloadSize >> 8U) & 0xFFU));
    message[1] = byte(static_cast<unsigned int>(payloadSize & 0xFFU));
    message[2] = byte(1);
    if (aSize > 3) {
        message[3] = byte(static_cast<unsigned char>(aType));
    }
    return message;
}

std::vector<std::byte> makePacket(std::uint16_t aStreamId,
                                  const std::vector<std::byte>& aPayload) {
    std::vector<std::byte> packet(ouch::PacketHeaderSize + aPayload.size(), byte(0));
    packet[0] = byte(static_cast<unsigned int>((aStreamId >> 8U) & 0xFFU));
    packet[1] = byte(static_cast<unsigned int>(aStreamId & 0xFFU));
    const std::uint32_t payloadSize = static_cast<std::uint32_t>(aPayload.size());
    packet[2] = byte(static_cast<unsigned int>((payloadSize >> 24U) & 0xFFU));
    packet[3] = byte(static_cast<unsigned int>((payloadSize >> 16U) & 0xFFU));
    packet[4] = byte(static_cast<unsigned int>((payloadSize >> 8U) & 0xFFU));
    packet[5] = byte(static_cast<unsigned int>(payloadSize & 0xFFU));
    std::copy(aPayload.begin(), aPayload.end(), packet.begin() + 6);
    return packet;
}


TEST(OuchMessageStats, TracksCountsAndSharesPerStream) {
    ouch::MessageStats stats;
    stats.recordMessage(8, 'A');
    stats.recordMessage(8, 'A');
    stats.recordMessage(8, 'E');
    stats.addExecutedShares(8, 12);
    stats.recordMessage(2, 'S');

    ASSERT_EQ(stats.streams().size(), 2U);
    EXPECT_EQ(stats.streams().at(8).myCounts.at('A'), 2U);
    EXPECT_EQ(stats.streams().at(8).myCounts.at('E'), 1U);
    EXPECT_EQ(stats.streams().at(8).myExecutedShares, 12U);
    EXPECT_EQ(stats.streams().begin()->first, 2U);
    EXPECT_FALSE(stats.hasOverflowed());
}

TEST(OuchMessageStats, SaturatesExecutedShareTotalInsteadOfWrapping) {
    ouch::MessageStats stats;
    stats.addExecutedShares(3, std::numeric_limits<std::uint64_t>::max());
    stats.addExecutedShares(3, 1);

    EXPECT_EQ(stats.streams().at(3).myExecutedShares,
              std::numeric_limits<std::uint64_t>::max());
    EXPECT_TRUE(stats.hasOverflowed());
}

TEST(OuchStatsReporter, PrintsStreamsInOrderAndColumnsInConfiguredOrder) {
    ouch::MessageStats stats;
    stats.recordMessage(9, 'A');
    stats.recordMessage(2, 'S');
    stats.addExecutedShares(9, 15);

    auto reporter = ouch::makeReporter(ouch::AllMessages{});
    std::ostringstream output;
    reporter.print(output, stats);

    const std::string report = output.str();
    EXPECT_LT(report.find("Stream\tAccepted\tSystem Event\tReplaced"),
              report.find("2\t0\t1"));
    EXPECT_LT(report.find("2\t0\t1"), report.find("9\t1\t0"));
    EXPECT_NE(report.find("9\t1\t0\t0\t0\t0\t15"), std::string::npos);
}

TEST(OuchStatsHandlers, RegistersAllDeclaredMessageTypes) {
    ouch::MessageStats stats;
    ouch::MessageDispatcher dispatcher;
    ouch::registerStatsHandlers(dispatcher, stats, ouch::AllMessages{});

    std::vector<std::byte> executed = makeMessage('E', ouch::ExecutedMessage::Size);
    executed[26] = byte(0);
    executed[27] = byte(0);
    executed[28] = byte(0);
    executed[29] = byte(23);

    const auto result = dispatcher.dispatch(ouch::MessageContext{42}, executed);
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(stats.streams().size(), 1U);
    EXPECT_EQ(stats.streams().at(42).myCounts.at('E'), 1U);
    EXPECT_EQ(stats.streams().at(42).myExecutedShares, 23U);
}

TEST(OuchPacketHandler, SplitsPacketPayloadAndPassesStreamContext) {
    ouch::PacketSplitter splitter(ouch::DefaultSplitterLimits);
    ouch::MessageDispatcher dispatcher;
    std::uint16_t observedStream = 0;
    int messages = 0;
    ASSERT_TRUE(dispatcher.on(static_cast<std::uint8_t>('A'),
        [&](const ouch::MessageContext& aContext, bytespool::Bytes) {
            observedStream = aContext.myStreamId;
            ++messages;
        }));
    ouch::MessageErrorCounts errors{};
    ouch::PacketHandler handler(splitter, dispatcher, errors);

    const auto message = makeMessage('A');
    const auto packet = makePacket(0x1234, message);
    const auto result = handler(packet, bytespool::FrameInfo{0, 0});

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, bytespool::FrameAction::Continue);
    EXPECT_EQ(observedStream, 0x1234);
    EXPECT_EQ(messages, 1);
    EXPECT_EQ(errors[static_cast<std::size_t>(bytespool::ErrorCode::UnknownType)], 0U);
}

TEST(OuchPacketHandler, ReassemblesMessageAcrossPacketFrames) {
    ouch::PacketSplitter splitter(ouch::DefaultSplitterLimits);
    ouch::MessageDispatcher dispatcher;
    int messages = 0;
    ASSERT_TRUE(dispatcher.on(static_cast<std::uint8_t>('A'),
        [&](const auto&, bytespool::Bytes) { ++messages; }));
    ouch::MessageErrorCounts errors{};
    ouch::PacketHandler handler(splitter, dispatcher, errors);

    const auto message = makeMessage('A');
    const std::vector<std::byte> prefix(message.begin(), message.begin() + 1);
    const std::vector<std::byte> suffix(message.begin() + 1, message.end());
    const auto firstPacket = makePacket(7, prefix);
    const auto secondPacket = makePacket(7, suffix);

    ASSERT_TRUE(handler(firstPacket, bytespool::FrameInfo{0, 0}));
    EXPECT_EQ(messages, 0);
    ASSERT_TRUE(handler(secondPacket, bytespool::FrameInfo{1, firstPacket.size()}));
    EXPECT_EQ(messages, 1);
    EXPECT_EQ(splitter.bufferedBytes(), 0U);
}

TEST(OuchPacketHandler, CountsUnknownMessageTypeAsRecoverableError) {
    ouch::PacketSplitter splitter(ouch::DefaultSplitterLimits);
    ouch::MessageDispatcher dispatcher;
    ouch::MessageErrorCounts errors{};
    ouch::PacketHandler handler(splitter, dispatcher, errors);
    const auto packet = makePacket(1, makeMessage('X'));

    const auto result = handler(packet, bytespool::FrameInfo{0, 0});

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(errors[static_cast<std::size_t>(bytespool::ErrorCode::UnknownType)], 1U);
}


TEST(OuchPacketHandler, PreservesMalformedInnerFrameErrorCode) {
    ouch::PacketSplitter splitter(ouch::DefaultSplitterLimits);
    ouch::MessageDispatcher dispatcher;
    ouch::MessageErrorCounts errors{};
    ouch::PacketHandler handler(splitter, dispatcher, errors);
    const std::vector<std::byte> invalidLength{byte(0x04), byte(0x01)};
    const auto packet = makePacket(1, invalidLength); // declared 1025 > frame limit

    const auto result = handler(packet, bytespool::FrameInfo{0, 0});

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(errors[static_cast<std::size_t>(bytespool::ErrorCode::FrameTooLarge)], 1U);
}

TEST(OuchPacketHandler, ReturnsRecoverableFailureForShortPacketHeader) {
    ouch::PacketSplitter splitter(ouch::DefaultSplitterLimits);
    ouch::MessageDispatcher dispatcher;
    ouch::MessageErrorCounts errors{};
    ouch::PacketHandler handler(splitter, dispatcher, errors);
    const std::array shortPacket{byte(0), byte(1)};

    const auto result = handler(shortPacket, bytespool::FrameInfo{0, 0});

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), bytespool::FrameFailure::MessageTooShort);
}

}  // namespace
