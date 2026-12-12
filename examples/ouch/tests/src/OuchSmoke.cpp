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
std::byte b(unsigned int value) { return static_cast<std::byte>(value); }
std::vector<std::byte> msg(char code, std::size_t body = 0) {
    const std::size_t payload = 2 + body;
    std::vector<std::byte> out(payload + 2, b(0));
    out[0] = b(static_cast<unsigned int>(payload >> 8U));
    out[1] = b(static_cast<unsigned int>(payload & 0xFFU));
    out[2] = b(1);
    out[3] = b(static_cast<unsigned char>(code));
    return out;
}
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
