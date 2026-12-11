/**
 * @file Registration.hpp
 * @brief Benchmark naming and the measurement policy shared by every case.
 *
 * @details Two things must be identical for all cases, otherwise results cannot
 *          be compared: how a case is named, and how often and in which unit it
 *          is measured. Both are defined once here.
 *
 * @par Naming scheme
 * `<Group>/<Case>/<dataset>[/chunk_<bytes>]`, for example
 * `Reader/NoOp/mixed-seed-0xB17E/chunk_65536` or `Baseline/Memcpy/small-32B`.
 * Names are the keys used by tools/bench_tool.py to match results between runs.
 * Renaming a case breaks its history, so rename only deliberately.
 */
#pragma once

#include "suite/Dataset.hpp"
#include "suite/SuiteConfig.hpp"

#include <benchmark/benchmark.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace bytespool::benchmarking {

/**
 * @brief Builds the stable benchmark name for a case.
 * @param[in] aGroup Broad category, for example "Reader", "Baseline" or "File".
 * @param[in] aCase What is measured, for example "NoOp" or "Memcpy".
 * @param[in] aKind Dataset the case runs on.
 * @param[in] aChunkSize Reader chunk size, or 0 if the case has no chunk size.
 * @return The full name, following the scheme in the file comment.
 */
[[nodiscard]] inline std::string caseName(std::string_view aGroup, std::string_view aCase,
                                          DatasetKind aKind, std::size_t aChunkSize = 0) {
    std::string name{aGroup};
    name += '/';
    name += aCase;
    name += '/';
    name += datasetName(aKind);
    if (aChunkSize != 0) {
        name += "/chunk_";
        name += std::to_string(aChunkSize);
    }
    return name;
}

/**
 * @brief Registers a benchmark with the suite's shared measurement policy.
 * @tparam TBody Callable taking `benchmark::State&`.
 * @param[in] aName Name from caseName().
 * @param[in] aBody The benchmark function.
 * @return The registered benchmark, so a case can add its own options
 *         (for example UseRealTime()).
 *
 * @details Policy: results in microseconds, RepetitionCount repetitions, and
 *          DisplayAggregatesOnly. The console shows only mean/median/stddev/cv,
 *          but the saved JSON keeps every individual repetition. (The similar
 *          ReportAggregatesOnly would drop the raw repetitions from the file,
 *          which makes later noise analysis impossible.)
 */
template <typename TBody>
benchmark::internal::Benchmark* registerCase(const std::string& aName, TBody&& aBody) {
    benchmark::internal::Benchmark* registered =
        benchmark::RegisterBenchmark(aName.c_str(), std::forward<TBody>(aBody));
    registered->Unit(benchmark::kMicrosecond)
        ->Repetitions(RepetitionCount)
        ->DisplayAggregatesOnly(true);
    return registered;
}

}  // namespace bytespool::benchmarking
