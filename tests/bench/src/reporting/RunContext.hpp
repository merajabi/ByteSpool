/**
 * @file RunContext.hpp
 * @brief Describes the build, the machine and the suite configuration of a run.
 *
 * @details A timing number is only meaningful together with the conditions it
 *          was measured under. Everything listed here is stored in the "context"
 *          section of the JSON result file, so bench_tool.py can warn when two
 *          result files were produced under different conditions.
 */
#pragma once

#include <string>

namespace bytespool::benchmarking {

/**
 * @brief Information fixed when the benchmark executable was built.
 * @details Filled from BYTESPOOL_* compile definitions (set in CMake). Missing
 *          values are reported as "unknown".
 */
struct BuildInfo {
    std::string myBuildType;       ///< CMake build type, for example "Release".
    std::string myCompiler;        ///< Compiler name and version.
    std::string myCompilerFlags;   ///< Flags the code was compiled with.
    std::string myGitCommit;       ///< Full commit hash at configure time.
    std::string myGitDirty;        ///< "clean" or "dirty" (uncommitted changes).
    std::string myStandardLibrary; ///< Standard library name and version.
};

/// @return Build information of this executable.
[[nodiscard]] BuildInfo currentBuildInfo();

/**
 * @brief Identifies one benchmark run.
 */
struct RunIdentity {
    std::string myStartedUtc;  ///< Start time, ISO 8601, for example "2026-12-11T10:15:30Z".
    std::string myLabel;       ///< Optional free-text label given by the user.
};

/**
 * @brief Adds all run metadata to the Google Benchmark context.
 * @param[in] aIdentity Identity of this run.
 * @details Must be called after benchmark::Initialize and before
 *          RunSpecifiedBenchmarks. The values appear in the console header and
 *          in the "context" object of the JSON file.
 */
void addBenchmarkContext(const RunIdentity& aIdentity);

}  // namespace bytespool::benchmarking
