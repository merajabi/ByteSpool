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

/**
 * @file bench_reader.cpp
 * @brief Google Benchmark suite for ByteSpool's reader pipeline.
 *
 * @details Every case processes roughly 64 MiB of generated frames and reports
 *          throughput alongside counters for allocations per iteration, bytes
 *          allocated per iteration, peak buffer capacity, and chunk size.
 *
 * @par Why these benchmarks exist
 * The library claims allocation-free steady-state framing. Timing alone cannot
 * prove that - an allocator hit can be hidden by cache effects - so tracking
 * wraps each iteration via ScopedAllocationCounter. The BM_* cases compare the
 * generic reader against a hand parser and raw memcpy, and measure the cost of
 * typed field access, std::function dispatch, checksum callbacks, and file I/O.
 *
 * @par Measurement guard
 * Benchmarks are guarded in CMake against Debug and sanitizer builds: timing
 * under those configurations is meaningless, so the suite is not registered.
 */

namespace {

/**
 * @brief Two-byte big-endian length field at offset 0, used throughout the suite.
 * @details FrameHeaderLayout exposes it to MessageView; ReaderFramer uses it to
 *          locate the length at the start of every generated frame.
 */
using LengthField = bytespool::Field<std::uint16_t, 0>;
using FrameHeaderLayout = bytespool::Layout<LengthField>;
using ReaderFramer = bytespool::LengthPrefixedFramer<
    LengthField, 2, 8192, bytespool::LengthMeaning::PayloadOnly>;
using SpanReader = bytespool::StreamReader<bytespool::SpanSource, ReaderFramer>;
using FileReader = bytespool::StreamReader<bytespool::FileSource, ReaderFramer>;

/**
 * @brief Target input size (64 MiB) for every generated dataset.
 * @note Large enough to amortise setup and make throughput figures stable.
 */
constexpr std::size_t TargetInputBytes = 64U * 1024U * 1024U;
/**
 * @brief Chunk sizes exercised by the in-memory reader cases.
 * @details Range spans 4 KiB to 1 MiB, including 4098 (deliberately unaligned
 *          to the frame size) so read-ahead effects are visible.
 */
constexpr std::array<std::size_t, 6> ReaderChunks{
    4096U, 4098U, 16U * 1024U, 64U * 1024U, 256U * 1024U, 1024U * 1024U};
/**
 * @brief Chunk sizes exercised by the file-backed reader case.
 * @details Smaller set than ReaderChunks because file I/O already dominates.
 */
constexpr std::array<std::size_t, 4> FileChunks{
    16U * 1024U, 64U * 1024U, 256U * 1024U, 1024U * 1024U};

/**
 * @brief Selects one of the three generated input datasets.
 * @details Values match the integer arguments passed via ->Args / ->Arg and
 *          decoded by datasetKind().
 */
enum class DatasetKind : int { SmallFixed = 0, LargeFixed = 1, Mixed = 2 };

/**
 * @brief Generated input bytes plus the expected frame count and a label.
 */
struct Dataset {
    std::vector<std::byte> myBytes;
    std::size_t myFrameCount{0};
    std::string myName;
};

/**
 * @brief Appends one length-prefixed frame to a dataset buffer.
 * @param[in,out] aOutput Destination vector.
 * @param[in] aPayloadSize Payload byte count (must fit in uint16_t).
 * @param[in] aFrameIndex Index used to vary payload bytes between frames.
 * @note Payload values follow (aFrameIndex + index * 17) & 0xFF, so the data is
 *       deterministic and non-uniform.
 */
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

/**
 * @brief Builds a dataset of equal-sized frames totalling about TargetInputBytes.
 * @param[in] aPayloadSize Payload byte count for every frame.
 * @param[in] aName Dataset label used in custom context.
 * @return Generated dataset with the exact frame count recorded.
 */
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

/**
 * @brief Builds a dataset of pseudo-random frame sizes totalling about 64 MiB.
 * @return Deterministic mixed dataset ("mixed-seed-0xB17E"), payloads 13..82
 *         bytes from a fixed-seed mt19937.
 * @par Why this matters
 * Uniform frames let the reader align reads to frame boundaries by accident;
 * mixed sizes force frames to straddle chunk boundaries.
 */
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

/**
 * @brief Returns one of the three function-local static datasets.
 * @param[in] aKind Dataset selector.
 * @return Reference to the cached dataset; falls back to Mixed for invalid values.
 * @note Function-local statics avoid repeating 64 MiB of generation per benchmark.
 */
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

/**
 * @brief Converts a benchmark integer argument to DatasetKind.
 * @param[in] aValue Argument from aState.range(0).
 * @return Corresponding DatasetKind; invalid values fall through to the
 *         datasetFor() default.
 */
[[nodiscard]] DatasetKind datasetKind(std::int64_t aValue) {
    return static_cast<DatasetKind>(static_cast<int>(aValue));
}

/**
 * @brief Publishes throughput, allocation, and buffer diagnostics for one case.
 * @param[in,out] aState Benchmark state to attach counters to.
 * @param[in] aDataset Dataset whose size defines bytes processed.
 * @param[in] aChunkSize Reader chunk size in bytes.
 * @param[in] aFramesPerIteration Frames delivered per iteration.
 * @param[in] aAllocationCount Total allocations across all iterations.
 * @param[in] aAllocatedBytes Total requested bytes across all iterations.
 * @param[in] aPeakCapacity Total peak buffer capacity across all iterations.
 * @note Counts are accumulated across iterations then divided by the iteration
 *       count, so the reported values are per-iteration averages.
 */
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

/**
 * @brief Benchmark driver: runs the span reader once per benchmark iteration.
 * @tparam TCallback Frame callback type (plain lambda or std::function).
 * @param[in,out] aState Benchmark state driving the iteration loop.
 * @param[in] aDataset Input dataset.
 * @param[in] aChunkSize Reader chunk size.
 * @param[in,out] aCallback Frame callback invoked for every delivered frame.
 *
 * @details Each iteration opens an allocation-tracking window, constructs a
 *          StreamReader over the dataset, runs it, validates status and counts,
 *          and accumulates allocation/peak statistics. A failed validation calls
 *          SkipWithError so a broken reader cannot be mistaken for fast code.
 * @note benchmark::DoNotOptimize and ClobberMemory calls are deliberate: they
 *       keep the compiler from eliding the summary values after validation.
 */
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

/**
 * @brief Registers the (dataset, chunk size) argument grid for span cases.
 * @param[in,out] aBenchmark Benchmark to configure.
 */
void applyReaderArguments(benchmark::internal::Benchmark* aBenchmark) {
    for (int kind = 0; kind < 3; ++kind) {
        for (const std::size_t chunk : ReaderChunks) {
            aBenchmark->Args({kind, static_cast<std::int64_t>(chunk)});
        }
    }
}

/**
 * @brief BM_StreamReader: end-to-end span reader with a no-op frame callback.
 * @details Measures the base cost of framing, buffering, and iteration over the
 *          full (dataset x chunk-size) grid. This is the reference point for all
 *          other span-reader cases.
 */
void BM_StreamReader(benchmark::State& aState) {
    const Dataset& dataset = datasetFor(datasetKind(aState.range(0)));
    const auto chunkSize = static_cast<std::size_t>(aState.range(1));
    auto callback = [](bytespool::Bytes, const bytespool::FrameInfo&) {
        return bytespool::FrameAction::Continue;
    };
    runSpanReader(aState, dataset, chunkSize, callback);
}

/**
 * @brief BM_StreamReaderFieldRead: cost of typed field access per frame.
 * @details Mixed dataset, 64 KiB chunks. The callback builds a MessageView over
 *          the frame header layout and reads the length field, accumulating it
 *          into a total that is kept alive with DoNotOptimize.
 * @par Why this matters
 * Isolates the price of validation + big-endian decode on the hot path.
 */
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

/**
 * @brief BM_StreamReaderStdFunction: same field read through std::function.
 * @details Identical work to BM_StreamReaderFieldRead, but the callback is stored
 *          in a std::function to quantify the type-erasure cost.
 */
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

/**
 * @brief BM_StreamReaderChecksum: cost of a callback that scans every payload byte.
 * @details Mixed dataset, 64 KiB chunks. The callback folds each byte into a
 *          checksum with multiplier 131, representing a realistic consumer that
 *          touches all frame data.
 */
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

/**
 * @brief Registers the dataset-only argument grid for baseline cases.
 * @param[in,out] aBenchmark Benchmark to configure.
 */
void applyDatasetArguments(benchmark::internal::Benchmark* aBenchmark) {
    for (int kind = 0; kind < 3; ++kind) {
        aBenchmark->Arg(kind);
    }
}

/**
 * @brief BM_MemcpyBaseline: memory-bandwidth upper bound.
 * @details Copies the whole dataset into a preallocated buffer with std::memcpy
 *          each iteration. No framing, no allocations inside the loop; shows what
 *          throughput looks like with all parsing removed.
 */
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

/**
 * @brief BM_HandParserBaseline: hand-written framing controller.
 * @details Walks the dataset directly, reading the two-byte length, validating
 *          that the frame fits, and updating a checksum. Reports frames/s for
 *          comparison with the generic reader.
 * @par Why this matters
 * The cost of the public abstraction is BM_StreamReader minus this baseline.
 */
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

/**
 * @brief RAII temporary binary file holding one benchmark dataset.
 *
 * @details Writes the dataset to a uniquely named file under the system temp
 *          directory and removes it on destruction.
 *
 * @par Deliberate simplification
 * ponytail: /tmp is often tmpfs, so the file benchmark may be RAM-backed.
 * Use a disk-backed temp directory for real disk I/O numbers.
 */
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

/**
 * @brief Returns the cached file for a dataset kind.
 * @param[in] aKind Dataset selector.
 * @return Reference to a function-local static file; falls back to Mixed.
 */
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

/**
 * @brief Registers the (dataset, chunk size) grid for the file case.
 * @param[in,out] aBenchmark Benchmark to configure.
 */
void applyFileArguments(benchmark::internal::Benchmark* aBenchmark) {
    for (int kind = 0; kind < 3; ++kind) {
        for (const std::size_t chunk : FileChunks) {
            aBenchmark->Args({kind, static_cast<std::int64_t>(chunk)});
        }
    }
}

/**
 * @brief BM_FileSource: end-to-end reader over a file-backed source.
 * @details Opens the generated file each iteration, runs the reader with a no-op
 *          callback, validates the result, and reports allocation and peak
 *          diagnostics plus throughput. Uses real time because file I/O blocks.
 * @par Why this matters
 * Compares stream buffering behaviour against the in-memory SpanSource path.
 */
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

/**
 * @brief Reads the first line of a file, or "unavailable" when unreadable.
 * @param[in] aPath File to read.
 * @return First line as a string.
 */
[[nodiscard]] std::string readFirstLine(const std::filesystem::path& aPath) {
    std::ifstream input(aPath);
    std::string line;
    if (input && std::getline(input, line)) {
        return line;
    }
    return "unavailable";
}

/**
 * @brief Extracts a key's value from /proc/cpuinfo.
 * @param[in] aKey Substring to match before the colon.
 * @return Trimmed value, or "unavailable" when not found.
 */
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

/**
 * @brief Attaches build, compiler, commit, CPU, and input-size metadata to results.
 * @details Values come from BYTESPOOL_* macros defined at compile time and from
 *          /proc/sysfs reads; unknown values are reported explicitly.
 */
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

/**
 * @brief Benchmark entry point.
 * @param[in] argc Argument count.
 * @param[in] argv Argument vector.
 * @return 2 for unrecognised arguments, 0 on success.
 * @details Initializes Google Benchmark, adds custom context, runs the
 *          registered cases, and shuts down.
 */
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

/**
 * @brief Registers benchmark cases with shared unit/repetition policy.
 * @details Each case uses microseconds, five repetitions, and aggregate-only
 *          reporting so the median/stable result is what gets compared.
 * @note BM_MemcpyBaseline and BM_HandParserBaseline have dataset-only args;
 *       BM_FileSource has file-only args; all reader cases have (dataset, chunk).
 */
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
