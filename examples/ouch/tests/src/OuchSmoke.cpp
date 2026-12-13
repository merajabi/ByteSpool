/**
 * @file OuchSmoke.cpp
 * @brief Smoke tests for OUCH message processing, framing, and statistics.
 */

#include "MessageStats.hpp"
#include "OuchLayouts.hpp"
#include "OuchPacketHandler.hpp"
#include "OuchSplitter.hpp"
#include "StatsHandlers.hpp"
#include "StatsReporter.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <sstream>
#include <vector>

namespace {
/**
 * @brief Helper to cast unsigned integer to std::byte.
 */
std::byte b(unsigned int value) { return static_cast<std::byte>(value); }

/**
 * @brief Constructs a minimal OUCH message buffer.
 * @param code OUCH message type code.
 * @param body Size of additional payload.
 * @return Constructed message buffer.
 */
std::vector<std::byte> msg(char code, std::size_t body = 0) {
    const std::size_t payload = 2 + body;
    std::vector<std::byte> out(payload + 2, b(0));
    out[0] = b(static_cast<unsigned int>(payload >> 8U));
    out[1] = b(static_cast<unsigned int>(payload & 0xFFU));
    out[2] = b(1);
    out[3] = b(static_cast<unsigned char>(code));
    return out;
}

/**
 * @brief Constructs a packet buffer containing a payload.
 * @param stream Stream ID.
 * @param payload Vector of bytes for the payload.
 * @return Constructed packet buffer.
 */
std::vector<std::byte> packet(std::uint16_t stream, const std::vector<std::byte>& payload) {
    std::vector<std::byte> out(6 + payload.size(), b(0));
    out[0] = b(stream >> 8U); out[1] = b(stream & 0xFFU);
    const auto n = static_cast<std::uint32_t>(payload.size());
    out[2] = b(n >> 24U); out[3] = b((n >> 16U) & 0xFFU);
    out[4] = b((n >> 8U) & 0xFFU); out[5] = b(n & 0xFFU);
    std::copy(payload.begin(), payload.end(), out.begin() + 6);
    return out;
}
}

int main() {
    using Splitter = ouch::MessageSplitter<ouch::MessageFramer>;
    
    /**
     * @test
     * @scenario Multiple messages in one payload.
     * @arrange Two messages prepared in one payload buffer.
     * @act Feed payload to splitter.
     * @assert Two distinct messages handled; splitter buffer empty.
     * @why Verifies splitter correctly identifies and separates consecutive messages.
     */
    {
        Splitter splitter(ouch::DefaultSplitterLimits);
        auto first = msg('A');
        auto second = msg('S');
        std::vector<std::byte> payload = first;
        payload.insert(payload.end(), second.begin(), second.end());
        int count = 0;
        splitter.feed(1, payload, [&](bytespool::Bytes) { ++count; },
                      [](ouch::SplitterError) { assert(false); });
        assert(count == 2 && splitter.bufferedBytes() == 0);
    }
    
    /**
     * @test
     * @scenario Message split across multiple feeds.
     * @arrange Message broken into partial buffer feeds.
     * @act Feed first part, verify buffering; feed second part.
     * @assert Single message completed; splitter buffer empty.
     * @why Verifies splitter state management for partial packet processing.
     */
    {
        Splitter splitter(ouch::DefaultSplitterLimits);
        auto sample = msg('A');
        int count = 0;
        splitter.feed(2, bytespool::Bytes{sample.data(), 1},
                      [&](bytespool::Bytes) { ++count; },
                      [](ouch::SplitterError) { assert(false); });
        assert(splitter.bufferedBytes() == 1);
        splitter.feed(2, bytespool::Bytes{sample.data() + 1, sample.size() - 1},
                      [&](bytespool::Bytes) { ++count; },
                      [](ouch::SplitterError) { assert(false); });
        assert(count == 1 && splitter.bufferedBytes() == 0);
    }
    
    /**
     * @test
     * @scenario Message stats overflow detection.
     * @arrange Stats initialized; add max shares then +1.
     * @act Check overflow flag and print report.
     * @assert Stats overflow detected; report generated successfully.
     * @why Verifies saturation arithmetic logic in statistics tracking.
     */
    {
        ouch::MessageStats stats;
        stats.recordMessage(4, 'A');
        stats.addExecutedShares(4, std::numeric_limits<std::uint64_t>::max());
        stats.addExecutedShares(4, 1);
        assert(stats.hasOverflowed());
        auto reporter = ouch::makeReporter(ouch::AllMessages{});
        std::ostringstream output;
        reporter.print(output, stats);
        assert(output.str().find("Stream\tAccepted") == 0);
    }
    
    /**
     * @test
     * @scenario Packet handler dispatching.
     * @arrange Packet with message 'A' prepared; dispatcher registered for 'A'.
     * @act Process packet through handler.
     * @assert Message received with correct stream ID.
     * @why Verifies integration between packet handler, splitter, and dispatcher.
     */
    {
        Splitter splitter(ouch::DefaultSplitterLimits);
        ouch::MessageDispatcher dispatcher;
        int messages = 0;
        auto registered = dispatcher.on(static_cast<std::uint8_t>('A'),
            [&](const ouch::MessageContext& context, bytespool::Bytes) {
                assert(context.myStreamId == 0x1234);
                ++messages;
            });
        assert(registered);
        ouch::MessageErrorCounts errors{};
        ouch::PacketHandler handler(splitter, dispatcher, errors);
        auto frame = packet(0x1234, msg('A'));
        auto result = handler(frame, bytespool::FrameInfo{0, 0});
        assert(result && *result == bytespool::FrameAction::Continue && messages == 1);
    }
    
    /**
     * @test
     * @scenario Statistics handler updates.
     * @arrange Stats updated with Executed message.
     * @act Dispatch executed message with shares info.
     * @assert Stats reflects correct counts and shares.
     * @why Verifies automated statistics collection via message dispatcher.
     */
    {
        ouch::MessageStats stats;
        ouch::MessageDispatcher dispatcher;
        ouch::registerStatsHandlers(dispatcher, stats, ouch::AllMessages{});
        auto executed = msg('E', ouch::ExecutedMessage::Size - 4);
        // msg() includes a two-byte prefix plus packet/message type bytes.
        assert(executed.size() == ouch::ExecutedMessage::Size);
        executed[29] = b(23);
        auto result = dispatcher.dispatch(ouch::MessageContext{42}, executed);
        assert(result);
        assert(stats.streams().at(42).myCounts.at('E') == 1);
        assert(stats.streams().at(42).myExecutedShares == 23);
    }
}
