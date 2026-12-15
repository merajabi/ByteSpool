#include "MessageStats.hpp"
#include "OuchLayouts.hpp"
#include "OuchPacketHandler.hpp"
#include "OuchSplitter.hpp"
#include "StatsHandlers.hpp"

#include <bytespool/FileSource.hpp>
#include <bytespool/MessageView.hpp>
#include <bytespool/StreamReader.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <utility>

namespace {

using ItemCount = std::uint64_t;
using ByteCount = std::uint64_t;

// Expected wire sizes, including the two-byte OUCH length prefix.
// These are protocol expectations, not measured message sizes.
constexpr std::array ExpectedMessageSizes{
    std::pair{'S', ByteCount{13}},
    std::pair{'A', ByteCount{68}},
    std::pair{'U', ByteCount{82}},
    std::pair{'E', ByteCount{43}},
    std::pair{'C', ByteCount{31}}
};

std::optional<ByteCount> expectedMessageSize(char type)
{
    for (const auto& [knownType, size] : ExpectedMessageSizes) {
        if (knownType == type) {
            return size;
        }
    }

    return std::nullopt;
}

struct ReadResult {
    bytespool::RunSummary summary;
    ItemCount totalPackets{};
    ByteCount packetPayloadBytes{};
    std::size_t bufferedBytes{};
};

ReadResult readMessages(const char* filename, ouch::MessageStats& stats, ouch::MessageErrorCounts& errors)
{
    auto source = bytespool::FileSource::open(filename);

    if (!source) {
        throw std::runtime_error("Could not open input file");
    }

    ouch::MessageDispatcher dispatcher;
    ouch::registerStatsHandlers(dispatcher, stats, ouch::AllMessages{});

    ouch::MessageSplitter<ouch::MessageFramer> splitter(ouch::DefaultSplitterLimits);

    ouch::PacketHandler handler(splitter, dispatcher, errors);

    ReadResult result{};

    bytespool::StreamReader reader(std::move(*source), ouch::PacketFramer{});

    result.summary = reader.run(
        [&handler, &result](bytespool::Bytes frame, const bytespool::FrameInfo& info) {
            ++result.totalPackets;

            const auto header = bytespool::MessageView<ouch::PacketHeaderLayout>::create(frame);

            if (header) {
                result.packetPayloadBytes += header->template get<ouch::PayloadLengthField>();
            }

            return handler(frame, info);
        },
        [](const bytespool::ErrorContext& context) {
            std::cerr << "Stream read error: " << static_cast<int>(context.myCode) << '\n';

            return bytespool::ErrorAction::Stop;
        });

    result.bufferedBytes = splitter.bufferedBytes();
    return result;
}

void printStreamStatistics(const ouch::MessageStats& stats)
{
    std::cout << "\nMessage counts by stream:\n";

    for (const auto& [streamId, streamStats] : stats.streams()) {
        std::cout << "\nStream ID: " << streamId << '\n';

        for (const auto& [type, count] : streamStats.myCounts) {
            std::cout << "  Message type '" << type << "': " << count;

            if (const auto size = expectedMessageSize(type)) {
                std::cout << ", expected bytes: " << count * *size;
            } else {
                std::cout << " (unknown message type)";
            }

            std::cout << '\n';
        }

        std::cout << "  Executed shares: " << streamStats.myExecutedShares << '\n';
    }
}

void printTotalStatistics(const ouch::MessageStats& stats, const ReadResult& result)
{
    ItemCount totalMessages = 0;
    ItemCount totalExecutedShares = 0;
    ByteCount expectedMessageBytes = 0;

    std::array<ItemCount, ExpectedMessageSizes.size()> totalsByType{};

    for (const auto& [streamId, streamStats] : stats.streams()) {
        (void)streamId;

        totalExecutedShares += streamStats.myExecutedShares;

        for (const auto& [type, count] : streamStats.myCounts) {
            totalMessages += count;

            for (std::size_t i = 0; i < ExpectedMessageSizes.size(); ++i) {
                if (ExpectedMessageSizes[i].first == type) {
                    totalsByType[i] += count;
                    expectedMessageBytes += count * ExpectedMessageSizes[i].second;
                    break;
                }
            }
        }
    }

    std::cout << "\nTotals:\n"
              << "  Streams: " << stats.streams().size() << '\n'
              << "  Packets: " << result.totalPackets << '\n'
              << "  Messages: " << totalMessages << '\n';

    for (std::size_t i = 0; i < ExpectedMessageSizes.size(); ++i) {
        std::cout << "  Type '" << ExpectedMessageSizes[i].first
                  << "': " << totalsByType[i]
                  << ", expected bytes: "
                  << totalsByType[i] * ExpectedMessageSizes[i].second
                  << '\n';
    }

    std::cout << "  Executed shares: " << totalExecutedShares << '\n';

    std::cout << "\nSanity checks:\n"
              << "  Packet payload bytes: "
              << result.packetPayloadBytes << '\n'
              << "  Expected bytes for known messages: "
              << expectedMessageBytes << '\n'
              << "  Remaining splitter bytes: "
              << result.bufferedBytes << '\n';

    if (result.bufferedBytes != 0) {
        std::cout << "  Warning: incomplete message data remains.\n";
    }

    if (stats.hasOverflowed()) {
        std::cout << "  Warning: one or more statistics counters overflowed.\n";
    }
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc != 2) {
        std::cerr << "Usage: " << argv[0] << " <binary-file>\n";
        return 2;
    }

    try {
        ouch::MessageStats stats;
        ouch::MessageErrorCounts errors{};

        const auto result = readMessages(argv[1], stats, errors);

        if (result.summary.myStatus != bytespool::RunStatus::CompletedEof) {
            std::cerr << "Stream reading did not complete successfully.\n";
            return 1;
        }

        printStreamStatistics(stats);
        printTotalStatistics(stats, result);

    } catch (const std::exception& exception) {
        std::cerr << "Error: " << exception.what() << '\n';
        return 1;
    }

    return 0;
}

