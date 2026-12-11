/**
 * @file ResultsOutput.cpp
 * @brief Implementation of result file naming and output flag handling.
 * @note Uses gmtime_r, so it targets POSIX systems (Linux, macOS).
 */
#include "reporting/ResultsOutput.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <string_view>
#include <system_error>

namespace bytespool::benchmarking {
namespace {

constexpr std::string_view ResultsDirFlag = "--bytespool_results_dir=";
constexpr std::string_view LabelFlag = "--bytespool_label=";
constexpr std::string_view NoSaveFlag = "--bytespool_no_save";
constexpr std::string_view BenchmarkOutFlag = "--benchmark_out=";

/**
 * @brief Formats a time as UTC text.
 * @param[in] aTime Point in time.
 * @param[in] aFormat strftime format string.
 * @return The formatted text.
 */
[[nodiscard]] std::string formatUtc(std::time_t aTime, const char* aFormat) {
    std::tm parts{};
    gmtime_r(&aTime, &parts);
    std::array<char, 40> buffer{};
    const std::size_t written = std::strftime(buffer.data(), buffer.size(), aFormat, &parts);
    return std::string(buffer.data(), written);
}

/// @return Text with every character outside [A-Za-z0-9._-] replaced by '-'.
[[nodiscard]] std::string sanitizeForFileName(std::string aText) {
    std::replace_if(
        aText.begin(), aText.end(),
        [](unsigned char c) {
            return !(std::isalnum(c) != 0 || c == '.' || c == '_' || c == '-');
        },
        '-');
    return aText;
}

}  // namespace

ResultsOptions extractResultsOptions(std::vector<std::string>& aArguments) {
    ResultsOptions options;
    if (const char* fromEnvironment = std::getenv("BYTESPOOL_BENCH_RESULTS_DIR")) {
        options.myDirectory = fromEnvironment;
    }

    std::vector<std::string> remaining;
    remaining.reserve(aArguments.size());
    for (std::string& argument : aArguments) {
        if (argument.starts_with(ResultsDirFlag)) {
            options.myDirectory = argument.substr(ResultsDirFlag.size());
        } else if (argument.starts_with(LabelFlag)) {
            options.myLabel = argument.substr(LabelFlag.size());
        } else if (argument == NoSaveFlag) {
            options.myShouldSave = false;
        } else {
            remaining.push_back(std::move(argument));
        }
    }
    aArguments = std::move(remaining);
    return options;
}

RunIdentity makeRunIdentity(const ResultsOptions& aOptions) {
    return RunIdentity{formatUtc(std::time(nullptr), "%Y-%m-%dT%H:%M:%SZ"), aOptions.myLabel};
}

std::string makeResultFileName(const RunIdentity& aIdentity, const BuildInfo& aBuild) {
    // "2026-12-11T10:15:30Z" -> "20261211T101530Z"
    std::string compactTime = aIdentity.myStartedUtc;
    std::erase_if(compactTime, [](char c) { return c == '-' || c == ':'; });

    std::string name = compactTime + "_" + aBuild.myGitCommit.substr(0, 8) + "_" +
                       aBuild.myBuildType;
    if (!aIdentity.myLabel.empty()) {
        name += "_" + aIdentity.myLabel;
    }
    return sanitizeForFileName(std::move(name)) + ".json";
}

std::optional<std::filesystem::path> addOutputArguments(
    std::vector<std::string>& aArguments, const ResultsOptions& aOptions,
    const RunIdentity& aIdentity) {
    const bool userChoseOutput = std::any_of(
        aArguments.begin(), aArguments.end(),
        [](const std::string& argument) { return argument.starts_with(BenchmarkOutFlag); });
    if (userChoseOutput || !aOptions.myShouldSave) {
        return std::nullopt;
    }

    std::error_code error;
    std::filesystem::create_directories(aOptions.myDirectory, error);
    if (error) {
        std::cerr << "warning: cannot create results directory "
                  << aOptions.myDirectory << " (" << error.message()
                  << "); results will not be saved\n";
        return std::nullopt;
    }

    const std::filesystem::path file =
        aOptions.myDirectory / makeResultFileName(aIdentity, currentBuildInfo());
    aArguments.push_back("--benchmark_out=" + file.string());
    aArguments.push_back("--benchmark_out_format=json");
    return file;
}

}  // namespace bytespool::benchmarking
