/**
 * @file TempInputFile.cpp
 * @brief Implementation of the temporary dataset files.
 */
#include "suite/TempInputFile.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>

namespace bytespool::benchmarking {

std::filesystem::path benchmarkFileDirectory() {
    if (const char* configured = std::getenv("BYTESPOOL_BENCH_TMPDIR")) {
        return std::filesystem::path{configured};
    }
    return std::filesystem::temp_directory_path();
}

TempInputFile::TempInputFile(const std::vector<std::byte>& aBytes) {
    static std::atomic_uint64_t nextId{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    myPath = benchmarkFileDirectory() /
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

TempInputFile::~TempInputFile() {
    std::error_code ignored;
    std::filesystem::remove(myPath, ignored);
}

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

}  // namespace bytespool::benchmarking
