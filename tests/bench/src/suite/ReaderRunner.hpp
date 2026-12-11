/**
 * @file ReaderRunner.hpp
 * @brief The shared measured loop used by every StreamReader benchmark.
 *
 * @details Reader benchmarks differ only in where the bytes come from (memory or
 *          a file) and in which callback consumes the frames. Everything else is
 *          identical and lives here, so each case file only states what is
 *          different about it.
 */
#pragma once

#include "suite/AllocationCounter.hpp"
#include "suite/Dataset.hpp"
#include "suite/RunStatistics.hpp"
#include "suite/SuiteConfig.hpp"
#include "suite/TempInputFile.hpp"

#include <bytespool/FileSource.hpp>
#include <bytespool/SpanSource.hpp>
#include <bytespool/StreamReader.hpp>

#include <benchmark/benchmark.h>

#include <cstddef>
#include <optional>
#include <type_traits>
#include <utility>

namespace bytespool::benchmarking {

/**
 * @brief Returns a function that creates a fresh in-memory source over a dataset.
 * @param[in] aDataset Dataset to read; must outlive the returned function.
 * @return Callable returning std::optional<SpanSource> (never empty).
 */
[[nodiscard]] inline auto openSpanSource(const Dataset& aDataset) {
    return [&aDataset]() {
        return std::optional<SpanSource>{SpanSource{aDataset.myBytes}};
    };
}

/**
 * @brief Returns a function that opens a fresh file source on a temporary file.
 * @param[in] aFile File to open; must outlive the returned function.
 * @return Callable returning std::optional<FileSource>; empty if opening fails.
 */
[[nodiscard]] inline auto openFileSource(const TempInputFile& aFile) {
    return [&aFile]() -> std::optional<FileSource> {
        auto source = FileSource::open(aFile.path());
        if (!source) {
            return std::nullopt;
        }
        return std::optional<FileSource>{std::move(*source)};
    };
}

/**
 * @brief Checks that a reader run processed the whole dataset successfully.
 * @param[in] aSummary Result of StreamReader::run().
 * @param[in] aDataset The dataset that was read.
 * @return true if the run ended cleanly at end of input with every frame and
 *         byte accounted for.
 * @note A benchmark that is fast because it silently skipped work is worse than
 *       no benchmark, so every iteration is validated.
 */
[[nodiscard]] inline bool matchesDataset(const RunSummary& aSummary,
                                         const Dataset& aDataset) noexcept {
    return aSummary.myStatus == RunStatus::CompletedEof &&
           aSummary.myFrames == aDataset.myFrameCount &&
           aSummary.myBytesConsumed == aDataset.myBytes.size();
}

/**
 * @brief Runs one StreamReader per benchmark iteration and records diagnostics.
 *
 * @tparam TOpenSource Callable returning an optional source (see openSpanSource
 *         and openFileSource).
 * @tparam TCallback Frame callback type (a functor or a std::function).
 * @param[in,out] aState Benchmark state driving the iteration loop.
 * @param[in] aDataset Input dataset.
 * @param[in] aChunkSize Reader chunk size in bytes.
 * @param[in] aOpenSource Creates the source for each iteration.
 * @param[in,out] aCallback Frame callback invoked for every delivered frame.
 *
 * @details Each iteration opens an allocation-tracking window, creates the source
 *          and the reader, runs it, validates the summary and accumulates
 *          allocation and buffer statistics. Opening the source is inside the
 *          measured window on purpose: the cost of starting a run is part of
 *          what users pay. A failed validation calls SkipWithError so a broken
 *          reader is reported as an error instead of a (fast) result.
 * @note benchmark::DoNotOptimize and ClobberMemory are deliberate: they keep the
 *       compiler from discarding the summary values after validation.
 */
template <typename TOpenSource, typename TCallback>
void runReaderLoop(benchmark::State& aState, const Dataset& aDataset,
                   std::size_t aChunkSize, TOpenSource aOpenSource, TCallback& aCallback) {
    RunStatistics statistics;

    for (auto _ : aState) {
        static_cast<void>(_);
        ScopedAllocationTracking tracking;

        auto source = aOpenSource();
        if (!source) {
            aState.SkipWithError("could not open the benchmark input source");
            break;
        }

        using Source = std::remove_reference_t<decltype(*source)>;
        StreamReader<Source, ReaderFramer> reader{
            std::move(*source), ReaderFramer{}, ReaderConfig{aChunkSize}};
        const auto summary = reader.run(
            aCallback, [](const ErrorContext&) { return ErrorAction::Stop; });
        const auto allocations = tracking.snapshot();

        if (!matchesDataset(summary, aDataset)) {
            aState.SkipWithError("StreamReader failed benchmark input validation");
            break;
        }

        statistics.add(allocations, summary);
        auto frames = summary.myFrames;
        auto bytesConsumed = summary.myBytesConsumed;
        benchmark::DoNotOptimize(frames);
        benchmark::DoNotOptimize(bytesConsumed);
        benchmark::ClobberMemory();
    }

    statistics.publish(aState, aDataset, aChunkSize);
}

}  // namespace bytespool::benchmarking
