/**
 * @file RunContext.cpp
 * @brief Collects build, machine and suite metadata for the result file.
 */
#include "reporting/RunContext.hpp"

#include "suite/Dataset.hpp"
#include "suite/SuiteConfig.hpp"
#include "suite/TempInputFile.hpp"

#include <benchmark/benchmark.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <version>

#ifndef BYTESPOOL_BUILD_TYPE
#define BYTESPOOL_BUILD_TYPE "unknown"
#endif
#ifndef BYTESPOOL_COMPILER
#define BYTESPOOL_COMPILER "unknown"
#endif
#ifndef BYTESPOOL_COMMIT
#define BYTESPOOL_COMMIT "unknown"
#endif
#ifndef BYTESPOOL_GIT_DIRTY
#define BYTESPOOL_GIT_DIRTY "unknown"
#endif
#ifndef BYTESPOOL_CXX_FLAGS
#define BYTESPOOL_CXX_FLAGS "unknown"
#endif

namespace bytespool::benchmarking {
namespace {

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
 * @brief Extracts a key's value from /proc/cpuinfo (Linux only).
 * @param[in] aKey Substring to match before the colon, for example "model name".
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

/// @return "libstdc++ <release>", "libc++ <version>" or "unknown".
[[nodiscard]] std::string standardLibraryName() {
#if defined(_LIBCPP_VERSION)
    return "libc++ " + std::to_string(_LIBCPP_VERSION);
#elif defined(_GLIBCXX_RELEASE)
    return "libstdc++ " + std::to_string(_GLIBCXX_RELEASE);
#else
    return "unknown";
#endif
}

/// @return The sizes joined by commas, for example "4096,4098,16384".
template <std::size_t N>
[[nodiscard]] std::string joinSizes(const std::array<std::size_t, N>& aSizes) {
    std::string text;
    for (std::size_t index = 0; index < N; ++index) {
        if (index != 0) {
            text += ',';
        }
        text += std::to_string(aSizes[index]);
    }
    return text;
}

/// @return "name=specification; name=specification; ..." for every dataset.
[[nodiscard]] std::string describeDatasets() {
    std::string text;
    for (const DatasetKind kind : AllDatasetKinds) {
        if (!text.empty()) {
            text += "; ";
        }
        text += std::string{datasetName(kind)} + "=" + datasetSpecification(kind);
    }
    return text;
}

}  // namespace

BuildInfo currentBuildInfo() {
    return BuildInfo{BYTESPOOL_BUILD_TYPE,  BYTESPOOL_COMPILER, BYTESPOOL_CXX_FLAGS,
                     BYTESPOOL_COMMIT,      BYTESPOOL_GIT_DIRTY, standardLibraryName()};
}

void addBenchmarkContext(const RunIdentity& aIdentity) {
    const BuildInfo build = currentBuildInfo();

    // Identity of the run
    benchmark::AddCustomContext("project", "ByteSpool");
    benchmark::AddCustomContext("bytespool_bench_schema", ResultsSchemaVersion);
    benchmark::AddCustomContext("run_started_utc", aIdentity.myStartedUtc);
    benchmark::AddCustomContext("run_label", aIdentity.myLabel);

    // How the code was built
    benchmark::AddCustomContext("build_type", build.myBuildType);
    benchmark::AddCustomContext("compiler", build.myCompiler);
    benchmark::AddCustomContext("compiler_flags", build.myCompilerFlags);
    benchmark::AddCustomContext("standard_library", build.myStandardLibrary);
    benchmark::AddCustomContext("git_commit", build.myGitCommit);
    benchmark::AddCustomContext("git_dirty", build.myGitDirty);

    // The machine (Google Benchmark itself adds cache sizes, CPU count and
    // whether CPU frequency scaling is enabled)
    benchmark::AddCustomContext("hardware_threads",
                                std::to_string(std::thread::hardware_concurrency()));
    benchmark::AddCustomContext("cpu_model", readProcValue("model name"));
    benchmark::AddCustomContext(
        "cpu_governor",
        readFirstLine("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"));
    benchmark::AddCustomContext("file_directory", benchmarkFileDirectory().string());

    // What the suite measures; a difference here makes results incomparable
    benchmark::AddCustomContext("input_size_bytes", std::to_string(TargetInputBytes));
    benchmark::AddCustomContext("repetitions", std::to_string(RepetitionCount));
    benchmark::AddCustomContext("reader_chunk_sizes", joinSizes(ReaderChunks));
    benchmark::AddCustomContext("file_chunk_sizes", joinSizes(FileChunks));
    benchmark::AddCustomContext("callback_chunk_size", std::to_string(CallbackChunkSize));
    benchmark::AddCustomContext("dataset_specs", describeDatasets());
}

}  // namespace bytespool::benchmarking
