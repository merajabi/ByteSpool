/**
 * @file ResultsOutput.hpp
 * @brief Command-line options and file naming for saved benchmark results.
 *
 * @details By default every run saves its results as JSON in a results directory,
 *          with a file name that sorts by time and shows the commit:
 *
 *              bench_results/20261211T101530Z_9fceb02d_Release_after-refactor.json
 *
 * @par ByteSpool options (removed from the command line before Google Benchmark sees it)
 * | option                          | meaning                                          |
 * |---------------------------------|--------------------------------------------------|
 * | --bytespool_results_dir=DIR     | where to save (default: ./bench_results, or the  |
 * |                                 | BYTESPOOL_BENCH_RESULTS_DIR environment variable)|
 * | --bytespool_label=TEXT          | short note added to the file name and context    |
 * | --bytespool_no_save             | do not save a result file                        |
 *
 * If the user passes Google Benchmark's own --benchmark_out=FILE, that choice wins
 * and nothing is added.
 */
#pragma once

#include "reporting/RunContext.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace bytespool::benchmarking {

/// Settings that control where results are saved.
struct ResultsOptions {
    std::filesystem::path myDirectory{"bench_results"};  ///< Output directory.
    std::string myLabel;                                 ///< Optional run label.
    bool myShouldSave{true};                             ///< false with --bytespool_no_save.
};

/**
 * @brief Parses and removes ByteSpool's own options from the argument list.
 * @param[in,out] aArguments Full argument list including the program name.
 *                           Recognised options are erased.
 * @return The parsed options (defaults for anything not given).
 */
[[nodiscard]] ResultsOptions extractResultsOptions(std::vector<std::string>& aArguments);

/**
 * @brief Creates the identity (start time and label) of the current run.
 * @param[in] aOptions Parsed options; supplies the label.
 * @return Identity with the current UTC time.
 */
[[nodiscard]] RunIdentity makeRunIdentity(const ResultsOptions& aOptions);

/**
 * @brief Builds the result file name for a run.
 * @param[in] aIdentity Run identity (time and label).
 * @param[in] aBuild Build information (commit and build type).
 * @return For example "20261211T101530Z_9fceb02d_Release_after-refactor.json".
 *         Characters other than letters, digits, '.', '_' and '-' become '-'.
 */
[[nodiscard]] std::string makeResultFileName(const RunIdentity& aIdentity,
                                             const BuildInfo& aBuild);

/**
 * @brief Adds Google Benchmark's output flags so the results are saved as JSON.
 * @param[in,out] aArguments Argument list; --benchmark_out and
 *                           --benchmark_out_format=json may be appended.
 * @param[in] aOptions Where and whether to save.
 * @param[in] aIdentity Identity used to name the file.
 * @return The file that will be written, or std::nullopt if nothing is saved
 *         (saving disabled, user chose their own file, or the directory could
 *         not be created; a warning is printed in the last case).
 */
[[nodiscard]] std::optional<std::filesystem::path> addOutputArguments(
    std::vector<std::string>& aArguments, const ResultsOptions& aOptions,
    const RunIdentity& aIdentity);

}  // namespace bytespool::benchmarking
