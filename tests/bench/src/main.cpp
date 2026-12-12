/**
 * @file main.cpp
 * @brief Entry point of the ByteSpool benchmark executable.
 *
 * @details The steps, in order:
 *          1. Remove ByteSpool's own options (--bytespool_*) from the arguments.
 *          2. Decide where the JSON result file goes and add Google Benchmark's
 *             output flags.
 *          3. Let Google Benchmark parse the remaining arguments.
 *          4. Add run metadata (build, machine, configuration) to the context.
 *          5. Register all cases and run them.
 *
 * @par Typical use
 *   bytespool_bench                                  # run all, save to ./bench_results
 *   bytespool_bench --bytespool_label=after-refactor # label the file name
 *   bytespool_bench --benchmark_filter='Reader/NoOp.*mixed.*'
 *   bytespool_bench --bytespool_no_save              # console only
 *
 *
 * @note Set the CPU governor to \c performance before benchmarking to reduce
 *       measurement noise. Restore it to \c powersave afterward.
 *
 * @code
 * cpupower frequency-info
 * sudo cpupower frequency-set -g performance
 * sudo cpupower frequency-set -g powersave
 * @endcode
 *
 * 
 * @return 0 on success, 2 for unrecognised arguments.
 */
#include "cases/Cases.hpp"
#include "reporting/ResultsOutput.hpp"
#include "reporting/RunContext.hpp"

#include <benchmark/benchmark.h>

#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    using namespace bytespool::benchmarking;

    std::vector<std::string> arguments(argv, argv + argc);
    const ResultsOptions options = extractResultsOptions(arguments);
    const RunIdentity identity = makeRunIdentity(options);
    const std::optional<std::filesystem::path> resultFile =
        addOutputArguments(arguments, options, identity);

    // Google Benchmark wants a classic argc/argv pair.
    std::vector<char*> rawArguments;
    rawArguments.reserve(arguments.size() + 1U);
    for (std::string& argument : arguments) {
        rawArguments.push_back(argument.data());
    }
    rawArguments.push_back(nullptr);
    int rawCount = static_cast<int>(arguments.size());

    benchmark::Initialize(&rawCount, rawArguments.data());
    if (benchmark::ReportUnrecognizedArguments(rawCount, rawArguments.data())) {
        return 2;
    }

    addBenchmarkContext(identity);
    registerAllCases();
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();

    if (resultFile) {
        std::cout << "\nResults saved to: " << resultFile->string() << '\n'
                  << "Compare with:  tools/bench_tool.py compare <baseline.json> "
                  << resultFile->string() << '\n';
    }
    return 0;
}
