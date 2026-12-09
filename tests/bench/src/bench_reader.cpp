#include "ArrayAllocationCounter.hpp"

#include <bytespool/Field.hpp>
#include <bytespool/FileSource.hpp>
#include <bytespool/LengthPrefixedFramer.hpp>
#include <bytespool/MessageView.hpp>
#include <bytespool/SpanSource.hpp>
#include <bytespool/StreamReader.hpp>

#include <benchmark/benchmark.h>

#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifndef BYTESPOOL_BUILD_TYPE
#define BYTESPOOL_BUILD_TYPE "unknown"
#endif
#ifndef BYTESPOOL_COMPILER
#define BYTESPOOL_COMPILER "unknown"
#endif
#ifndef BYTESPOOL_COMMIT
#define BYTESPOOL_COMMIT "unknown"
#endif
#ifndef BYTESPOOL_CXX_FLAGS
#define BYTESPOOL_CXX_FLAGS "unknown"
#endif

namespace {

using LengthField = bytespool::Field<std::uint16_t, 0>;
using FrameHeaderLayout = bytespool::Layout<LengthField>;
using ReaderFramer = bytespool::LengthPrefixedFramer<
    LengthField, 2, 8192, bytespool::LengthMeaning::PayloadOnly>;
using SpanReader = bytespool::StreamReader<bytespool::SpanSource, ReaderFramer>;
using FileReader = bytespool::StreamReader<bytespool::FileSource, ReaderFramer>;

constexpr std::size_t TargetInputBytes = 64U * 1024U * 1024U;
constexpr std::array<std::size_t, 6> ReaderChunks{
    4096U, 4098U, 16U * 1024U, 64U * 1024U, 256U * 1024U, 1024U * 1024U};
constexpr std::array<std::size_t, 4> FileChunks{
    16U * 1024U, 64U * 1024U, 256U * 1024U, 1024U * 1024U};

enum class DatasetKind : int { SmallFixed = 0, LargeFixed = 1, Mixed = 2 };

struct Dataset {
    std::vector<std::byte> myBytes;
    std::size_t myFrameCount{0};
    std::string myName;
};

void appendFrame(std::vector<std::byte>& aOutput, std::size_t aPayloadSize,
                 std::size_t aFrameIndex) {
    const auto length = static_cast<std::uint16_t>(aPayloadSize);
    aOutput.push_back(static_cast<std::byte>((length >> 8U) & 0xFFU));
    aOutput.push_back(static_cast<std::byte>(length & 0xFFU));
    for (std::size_t index = 0; index < aPayloadSize; ++index) {
        const auto value = static_cast<unsigned int>((aFrameIndex + index * 17U) & 0xFFU);
        aOutput.push_back(static_cast<std::byte>(value));
    }
}

Dataset makeFixedDataset(std::size_t aPayloadSize, std::string aName) {
    const std::size_t frameSize = 2U + aPayloadSize;
    const std::size_t frameCount = (TargetInputBytes + frameSize - 1U) / frameSize;

    Dataset dataset;
    dataset.myBytes.reserve(frameCount * frameSize);
    dataset.myFrameCount = frameCount;
    dataset.myName = std::move(aName);
    for (std::size_t index = 0; index < frameCount; ++index) {
        appendFrame(dataset.myBytes, aPayloadSize, index);
    }
    return dataset;
}

Dataset makeMixedDataset() {
    Dataset dataset;
    dataset.myBytes.reserve(TargetInputBytes + 128U);
    dataset.myName = "mixed-seed-0xB17E";
    std::mt19937 generator{0xB17EU};
    std::uniform_int_distribution<std::size_t> payloadLength{13U, 82U};

    while (dataset.myBytes.size() < TargetInputBytes) {
        appendFrame(dataset.myBytes, payloadLength(generator), dataset.myFrameCount);
        ++dataset.myFrameCount;
    }
    return dataset;
}

const Dataset& datasetFor(DatasetKind aKind) {
    static const Dataset small = makeFixedDataset(32U, "small-32B");
    static const Dataset large = makeFixedDataset(4096U, "large-4096B");
    static const Dataset mixed = makeMixedDataset();

    switch (aKind) {
        case DatasetKind::SmallFixed: return small;
        case DatasetKind::LargeFixed: return large;
        case DatasetKind::Mixed: return mixed;
    }
    return mixed;
}

[[nodiscard]] DatasetKind datasetKind(std::int64_t aValue) {
    return static_cast<DatasetKind>(static_cast<int>(aValue));
}

void setThroughputCounters(benchmark::State& aState, const Dataset& aDataset,
                           std::size_t aChunkSize, double aFramesPerIteration,
                           std::size_t aAllocationCount, std::size_t aAllocatedBytes,
                           std::size_t aPeakCapacity) {
    const double iterations = static_cast<double>(aState.iterations());
    if (iterations <= 0.0) {
        return;
    }

    aState.SetBytesProcessed(
        static_cast<std::int64_t>(aState.iterations()) *
        static_cast<std::int64_t>(aDataset.myBytes.size()));
    aState.counters["frames/s"] = benchmark::Counter(
        aFramesPerIteration * iterations, benchmark::Counter::kIsRate);
    aState.counters["allocations/iteration"] = benchmark::Counter(
        static_cast<double>(aAllocationCount) / iterations);
    aState.counters["allocated_bytes/iteration"] = benchmark::Counter(
        static_cast<double>(aAllocatedBytes) / iterations);
    aState.counters["peak_buffer_capacity/iteration"] = benchmark::Counter(
        static_cast<double>(aPeakCapacity) / iterations);
    aState.counters["chunk_bytes"] = static_cast<double>(aChunkSize);
    aState.counters["input_MiB"] =
        static_cast<double>(aDataset.myBytes.size()) / (1024.0 * 1024.0);
}

template <typename TCallback>
void runSpanReader(benchmark::State& aState, const Dataset& aDataset,
                   std::size_t aChunkSize, TCallback& aCallback) {
    std::size_t allocations = 0;
    std::size_t allocatedBytes = 0;
    std::size_t peakCapacity = 0;

    for (auto _ : aState) {
        static_cast<void>(_);
        bytespool::benchmarking::ScopedAllocationTracking tracking;
        SpanReader reader{
            bytespool::SpanSource{aDataset.myBytes}, ReaderFramer{},
            bytespool::ReaderConfig{aChunkSize}};
        const auto summary = reader.run(
            aCallback,
            [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Stop; });
        const auto snapshot = tracking.snapshot();

        if (summary.myStatus != bytespool::RunStatus::CompletedEof ||
            summary.myFrames != aDataset.myFrameCount ||
            summary.myBytesConsumed != aDataset.myBytes.size()) {
            aState.SkipWithError("StreamReader failed benchmark input validation");
            break;
        }

        allocations += snapshot.myCount;
        allocatedBytes += snapshot.myBytes;
        peakCapacity += summary.myPeakBufferCapacity;
        auto frames = summary.myFrames;
        auto bytesConsumed = summary.myBytesConsumed;
        benchmark::DoNotOptimize(frames);
        benchmark::DoNotOptimize(bytesConsumed);
        benchmark::ClobberMemory();
    }

    setThroughputCounters(aState, aDataset, aChunkSize,
                          static_cast<double>(aDataset.myFrameCount),
                          allocations, allocatedBytes, peakCapacity);
}

void applyReaderArguments(benchmark::internal::Benchmark* aBenchmark) {
    for (int kind = 0; kind < 3; ++kind) {
        for (const std::size_t chunk : ReaderChunks) {
            aBenchmark->Args({kind, static_cast<std::int64_t>(chunk)});
        }
    }
}

void BM_StreamReader(benchmark::State& aState) {
    const Dataset& dataset = datasetFor(datasetKind(aState.range(0)));
    const auto chunkSize = static_cast<std::size_t>(aState.range(1));
    auto callback = [](bytespool::Bytes, const bytespool::FrameInfo&) {
        return bytespool::FrameAction::Continue;
    };
    runSpanReader(aState, dataset, chunkSize, callback);
}

void BM_StreamReaderFieldRead(benchmark::State& aState) {
    const Dataset& dataset = datasetFor(DatasetKind::Mixed);
    const std::size_t chunkSize = 64U * 1024U;
    std::uint64_t totalLength = 0;
    auto callback = [&totalLength](bytespool::Bytes aFrame, const bytespool::FrameInfo&) {
        const auto view = bytespool::MessageView<FrameHeaderLayout>::create(aFrame);
        if (!view) {
            return bytespool::FrameOutcome{std::unexpected(bytespool::FrameFailure::MessageTooShort)};
        }
        totalLength += view->get<LengthField>();
        return bytespool::FrameOutcome{bytespool::FrameAction::Continue};
    };
    runSpanReader(aState, dataset, chunkSize, callback);
    benchmark::DoNotOptimize(totalLength);
}

void BM_StreamReaderStdFunction(benchmark::State& aState) {
    const Dataset& dataset = datasetFor(DatasetKind::Mixed);
    const std::size_t chunkSize = 64U * 1024U;
    std::uint64_t totalLength = 0;
    std::function<bytespool::FrameOutcome(bytespool::Bytes, const bytespool::FrameInfo&)> callback =
        [&totalLength](bytespool::Bytes aFrame, const bytespool::FrameInfo&) {
            const auto view = bytespool::MessageView<FrameHeaderLayout>::create(aFrame);
            if (!view) {
                return bytespool::FrameOutcome{
                    std::unexpected(bytespool::FrameFailure::MessageTooShort)};
            }
            totalLength += view->get<LengthField>();
            return bytespool::FrameOutcome{bytespool::FrameAction::Continue};
        };
    runSpanReader(aState, dataset, chunkSize, callback);
    benchmark::DoNotOptimize(totalLength);
}

void BM_StreamReaderChecksum(benchmark::State& aState) {
    const Dataset& dataset = datasetFor(DatasetKind::Mixed);
    const std::size_t chunkSize = 64U * 1024U;
    std::uint64_t checksum = 0;
    auto callback = [&checksum](bytespool::Bytes aFrame, const bytespool::FrameInfo&) {
        for (const std::byte value : aFrame) {
            checksum = (checksum * 131U) + std::to_integer<unsigned int>(value);
        }
        return bytespool::FrameAction::Continue;
    };
    runSpanReader(aState, dataset, chunkSize, callback);
    benchmark::DoNotOptimize(checksum);
}

void applyDatasetArguments(benchmark::internal::Benchmark* aBenchmark) {
    for (int kind = 0; kind < 3; ++kind) {
        aBenchmark->Arg(kind);
    }
}

void BM_MemcpyBaseline(benchmark::State& aState) {
    const Dataset& dataset = datasetFor(datasetKind(aState.range(0)));
    std::vector<std::byte> destination(dataset.myBytes.size());
    for (auto _ : aState) {
        static_cast<void>(_);
        std::memcpy(destination.data(), dataset.myBytes.data(), dataset.myBytes.size());
        benchmark::DoNotOptimize(destination.data());
        benchmark::ClobberMemory();
    }
    aState.SetBytesProcessed(
        static_cast<std::int64_t>(aState.iterations()) *
        static_cast<std::int64_t>(dataset.myBytes.size()));
}

void BM_HandParserBaseline(benchmark::State& aState) {
    const Dataset& dataset = datasetFor(datasetKind(aState.range(0)));
    for (auto _ : aState) {
        static_cast<void>(_);
        std::size_t offset = 0;
        std::uint64_t checksum = 0;
        std::size_t frameCount = 0;
        while (offset < dataset.myBytes.size()) {
            if (dataset.myBytes.size() - offset < 2U) {
                aState.SkipWithError("incomplete frame header in generated dataset");
                break;
            }
            const auto high = std::to_integer<std::uint16_t>(dataset.myBytes[offset]);
            const auto low = std::to_integer<std::uint16_t>(dataset.myBytes[offset + 1U]);
            const std::size_t frameSize = 2U + static_cast<std::size_t>((high << 8U) | low);
            if (frameSize > dataset.myBytes.size() - offset) {
                aState.SkipWithError("invalid frame length in generated dataset");
                break;
            }
            checksum += std::to_integer<unsigned int>(dataset.myBytes[offset + frameSize - 1U]);
            offset += frameSize;
            ++frameCount;
        }
        if (frameCount != dataset.myFrameCount) {
            aState.SkipWithError("hand parser frame count mismatch");
        }
        benchmark::DoNotOptimize(checksum);
        benchmark::DoNotOptimize(offset);
    }
    aState.SetBytesProcessed(
        static_cast<std::int64_t>(aState.iterations()) *
        static_cast<std::int64_t>(dataset.myBytes.size()));
    aState.counters["frames/s"] = benchmark::Counter(
        static_cast<double>(dataset.myFrameCount) * static_cast<double>(aState.iterations()),
        benchmark::Counter::kIsRate);
}

class TempInputFile {
public:
    // ponytail: /tmp is often tmpfs, so the file benchmark may be RAM-backed.
    // Use a disk-backed temp directory for real disk I/O numbers.
    explicit TempInputFile(const std::vector<std::byte>& aBytes) {
        static std::atomic_uint64_t nextId{0};
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        myPath = std::filesystem::temp_directory_path() /
            ("bytespool_bench_" + std::to_string(stamp) + "_" +
             std::to_string(nextId.fetch_add(1)) + ".bin");
        std::ofstream output(myPath, std::ios::binary);
        if (!output) {
            throw std::runtime_error("failed to create benchmark input file");
        }
        output.write(reinterpret_cast<const char*>(aBytes.data()),
                     static_cast<std::streamsize>(aBytes.size()));
        if (!output) {
            throw std::runtime_error("failed to write benchmark input file");
        }
    }

    ~TempInputFile() {
        std::error_code ignored;
        std::filesystem::remove(myPath, ignored);
    }

    TempInputFile(const TempInputFile&) = delete;
    TempInputFile& operator=(const TempInputFile&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return myPath; }

private:
    std::filesystem::path myPath;
};

const TempInputFile& fileFor(DatasetKind aKind) {
    static const TempInputFile small{datasetFor(DatasetKind::SmallFixed).myBytes};
    static const TempInputFile large{datasetFor(DatasetKind::LargeFixed).myBytes};
    static const TempInputFile mixed{datasetFor(DatasetKind::Mixed).myBytes};
    switch (aKind) {
        case DatasetKind::SmallFixed: return small;
        case DatasetKind::LargeFixed: return large;
        case DatasetKind::Mixed: return mixed;
    }
    return mixed;
}

void applyFileArguments(benchmark::internal::Benchmark* aBenchmark) {
    for (int kind = 0; kind < 3; ++kind) {
        for (const std::size_t chunk : FileChunks) {
            aBenchmark->Args({kind, static_cast<std::int64_t>(chunk)});
        }
    }
}

void BM_FileSource(benchmark::State& aState) {
    const DatasetKind kind = datasetKind(aState.range(0));
    const Dataset& dataset = datasetFor(kind);
    const TempInputFile& file = fileFor(kind);
    const auto chunkSize = static_cast<std::size_t>(aState.range(1));
    std::size_t allocations = 0;
    std::size_t allocatedBytes = 0;
    std::size_t peakCapacity = 0;

    for (auto _ : aState) {
        static_cast<void>(_);
        bytespool::benchmarking::ScopedAllocationTracking tracking;
        auto source = bytespool::FileSource::open(file.path());
        if (!source) {
            aState.SkipWithError("FileSource failed to open benchmark input");
            break;
        }
        FileReader reader{
            std::move(*source), ReaderFramer{}, bytespool::ReaderConfig{chunkSize}};
        const auto summary = reader.run(
            [](bytespool::Bytes, const bytespool::FrameInfo&) {
                return bytespool::FrameAction::Continue;
            },
            [](const bytespool::ErrorContext&) { return bytespool::ErrorAction::Stop; });
        if (summary.myStatus != bytespool::RunStatus::CompletedEof ||
            summary.myFrames != dataset.myFrameCount ||
            summary.myBytesConsumed != dataset.myBytes.size()) {
            aState.SkipWithError("FileSource reader failed benchmark input validation");
            break;
        }

        const auto snapshot = tracking.snapshot();
        allocations += snapshot.myCount;
        allocatedBytes += snapshot.myBytes;
        peakCapacity += summary.myPeakBufferCapacity;
        auto bytesConsumed = summary.myBytesConsumed;
        auto frames = summary.myFrames;
        benchmark::DoNotOptimize(bytesConsumed);
        benchmark::DoNotOptimize(frames);
    }

    setThroughputCounters(aState, dataset, chunkSize,
                          static_cast<double>(dataset.myFrameCount),
                          allocations, allocatedBytes, peakCapacity);
}

[[nodiscard]] std::string readFirstLine(const std::filesystem::path& aPath) {
    std::ifstream input(aPath);
    std::string line;
    if (input && std::getline(input, line)) {
        return line;
    }
    return "unavailable";
}

[[nodiscard]] std::string readProcValue(const std::string& aKey) {
    std::ifstream input("/proc/cpuinfo");
    std::string line;
    while (std::getline(input, line)) {
        const std::size_t separator = line.find(':');
        if (separator != std::string::npos &&
            line.substr(0, separator).find(aKey) != std::string::npos) {
            const std::size_t firstValue = line.find_first_not_of(" \t", separator + 1U);
            return firstValue == std::string::npos ? "unavailable" : line.substr(firstValue);
        }
    }
    return "unavailable";
}

void addBenchmarkContext() {
    benchmark::AddCustomContext("project", "ByteSpool");
    benchmark::AddCustomContext("build_type", BYTESPOOL_BUILD_TYPE);
    benchmark::AddCustomContext("compiler", BYTESPOOL_COMPILER);
    benchmark::AddCustomContext("compiler_flags", BYTESPOOL_CXX_FLAGS);
    benchmark::AddCustomContext("git_commit", BYTESPOOL_COMMIT);
    benchmark::AddCustomContext("hardware_threads",
                                std::to_string(std::thread::hardware_concurrency()));
    benchmark::AddCustomContext("cpu_model", readProcValue("model name"));
    benchmark::AddCustomContext("cpu_governor",
        readFirstLine("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"));
    benchmark::AddCustomContext("input_size_bytes", std::to_string(TargetInputBytes));
}

}  // namespace

int main(int argc, char** argv) {
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv)) {
        return 2;
    }
    addBenchmarkContext();
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
    return 0;
}

BENCHMARK(BM_StreamReader)
    ->Apply(applyReaderArguments)
    ->Unit(benchmark::kMicrosecond)
    ->Repetitions(5)
    ->ReportAggregatesOnly(true);

BENCHMARK(BM_StreamReaderFieldRead)
    ->Arg(0)
    ->Unit(benchmark::kMicrosecond)
    ->Repetitions(5)
    ->ReportAggregatesOnly(true);

BENCHMARK(BM_StreamReaderStdFunction)
    ->Arg(0)
    ->Unit(benchmark::kMicrosecond)
    ->Repetitions(5)
    ->ReportAggregatesOnly(true);

BENCHMARK(BM_StreamReaderChecksum)
    ->Arg(0)
    ->Unit(benchmark::kMicrosecond)
    ->Repetitions(5)
    ->ReportAggregatesOnly(true);

BENCHMARK(BM_MemcpyBaseline)
    ->Apply(applyDatasetArguments)
    ->Unit(benchmark::kMicrosecond)
    ->Repetitions(5)
    ->ReportAggregatesOnly(true);

BENCHMARK(BM_HandParserBaseline)
    ->Apply(applyDatasetArguments)
    ->Unit(benchmark::kMicrosecond)
    ->Repetitions(5)
    ->ReportAggregatesOnly(true);

BENCHMARK(BM_FileSource)
    ->Apply(applyFileArguments)
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond)
    ->Repetitions(5)
    ->ReportAggregatesOnly(true);
