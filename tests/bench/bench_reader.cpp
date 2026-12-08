#include "ArrayAllocationCounter.hpp"

#include <bytespool/SpanSource.hpp>
#include <bytespool/StreamReader.hpp>

#include <benchmark/benchmark.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace {

using LengthField = bytespool::Field<std::uint16_t, 0>;
using ReaderFramer = bytespool::LengthPrefixedFramer<
    LengthField, 2, 8192, bytespool::LengthMeaning::PayloadOnly>;
using Reader = bytespool::StreamReader<bytespool::SpanSource, ReaderFramer>;

[[nodiscard]] std::vector<std::byte> makeInput(
    std::size_t aPayloadSize, std::size_t aFrameCount) {
    constexpr std::size_t headerSize = 2;
    std::vector<std::byte> input;
    input.reserve((headerSize + aPayloadSize) * aFrameCount);

    const auto length = static_cast<std::uint16_t>(aPayloadSize);
    const auto highByte = static_cast<unsigned int>((length >> 8U) & 0xFFU);
    const auto lowByte = static_cast<unsigned int>(length & 0xFFU);

    for (std::size_t frameIndex = 0; frameIndex < aFrameCount; ++frameIndex) {
        input.push_back(static_cast<std::byte>(highByte));
        input.push_back(static_cast<std::byte>(lowByte));

        for (std::size_t byteIndex = 0; byteIndex < aPayloadSize; ++byteIndex) {
            const auto value = static_cast<unsigned int>(
                (frameIndex + byteIndex) & 0xFFU);
            input.push_back(static_cast<std::byte>(value));
        }
    }

    return input;
}

void BM_StreamReader(benchmark::State& aState) {
    const auto payloadSize = static_cast<std::size_t>(aState.range(0));
    const auto frameCount = static_cast<std::size_t>(aState.range(1));
    const auto chunkSize = static_cast<std::size_t>(aState.range(2));
    const auto input = makeInput(payloadSize, frameCount);

    std::size_t totalBufferAllocations = 0;
    std::size_t totalBufferBytesAllocated = 0;

    for (auto iteration : aState) {
        static_cast<void>(iteration);
        bytespool::benchmarking::ScopedArrayAllocationTracking allocationTracking;

        Reader reader{
            bytespool::SpanSource{input},
            ReaderFramer{},
            bytespool::ReaderConfig{chunkSize}};

        std::size_t deliveredFrames = 0;
        const auto summary = reader.run(
            [&deliveredFrames](bytespool::Bytes, const bytespool::FrameInfo&) {
                ++deliveredFrames;
                return bytespool::FrameAction::Continue;
            },
            [](const bytespool::ErrorContext&) {
                return bytespool::ErrorAction::Stop;
            });

        const auto allocations = allocationTracking.snapshot();
        totalBufferAllocations += allocations.myCount;
        totalBufferBytesAllocated += allocations.myBytes;

        if (summary.myStatus != bytespool::RunStatus::CompletedEof ||
            deliveredFrames != frameCount || summary.myBytesConsumed != input.size()) {
            aState.SkipWithError("StreamReader did not process the benchmark input correctly");
            break;
        }

        benchmark::DoNotOptimize(summary.myFrames);
        benchmark::DoNotOptimize(summary.myBytesConsumed);
        benchmark::ClobberMemory();
    }

    if (aState.iterations() > 0) {
        const double iterationCount = static_cast<double>(aState.iterations());
        aState.counters["buffer_allocations/iteration"] = benchmark::Counter(
            static_cast<double>(totalBufferAllocations) / iterationCount);
        aState.counters["buffer_bytes/iteration"] = benchmark::Counter(
            static_cast<double>(totalBufferBytesAllocated) / iterationCount);
        const double processedFrames =
            static_cast<double>(frameCount) * iterationCount;
        aState.counters["frames/s"] = benchmark::Counter(
            processedFrames, benchmark::Counter::kIsRate);
        aState.SetBytesProcessed(
            static_cast<std::int64_t>(aState.iterations()) *
            static_cast<std::int64_t>(input.size()));
    }
}

BENCHMARK(BM_StreamReader)
    ->ArgNames({"payload_bytes", "frames", "chunk_bytes"})
    ->Args({32, 2048, 1})
    ->Args({32, 2048, 7})
    ->Args({32, 2048, 4096})
    ->Args({32, 2048, 1048576})
    ->Args({4096, 128, 1})
    ->Args({4096, 128, 7})
    ->Args({4096, 128, 4096})
    ->Args({4096, 128, 1048576})
    ->Unit(benchmark::kMillisecond);

}  // namespace

BENCHMARK_MAIN();
