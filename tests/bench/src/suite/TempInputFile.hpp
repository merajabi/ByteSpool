/**
 * @file TempInputFile.hpp
 * @brief Temporary on-disk copies of the datasets, for the FileSource benchmarks.
 */
#pragma once

#include "suite/Dataset.hpp"

#include <cstddef>
#include <filesystem>
#include <vector>

namespace bytespool::benchmarking {

/**
 * @brief Directory in which benchmark input files are created.
 * @return The value of the BYTESPOOL_BENCH_TMPDIR environment variable if set,
 *         otherwise the system temporary directory.
 * @warning /tmp is often a RAM-backed tmpfs, so file benchmarks there measure
 *          system-call and copy cost, not disk speed. Point
 *          BYTESPOOL_BENCH_TMPDIR at a real disk to measure actual I/O.
 *          The chosen directory is recorded in the result file.
 */
[[nodiscard]] std::filesystem::path benchmarkFileDirectory();

/**
 * @brief RAII temporary binary file holding one benchmark dataset.
 * @details Writes the bytes to a uniquely named file in benchmarkFileDirectory()
 *          and removes the file on destruction, even if the benchmark fails.
 */
class TempInputFile {
public:
    /**
     * @brief Creates the file and writes the bytes into it.
     * @param[in] aBytes Content to write.
     * @throws std::runtime_error if the file cannot be created or written.
     */
    explicit TempInputFile(const std::vector<std::byte>& aBytes);

    ~TempInputFile();

    TempInputFile(const TempInputFile&) = delete;
    TempInputFile& operator=(const TempInputFile&) = delete;

    /// @return Path of the temporary file.
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return myPath; }

private:
    std::filesystem::path myPath;
};

/**
 * @brief Returns the cached temporary file for a dataset kind, creating it on first use.
 * @param[in] aKind Dataset selector.
 * @return Reference valid until the process exits (the file is then deleted).
 */
[[nodiscard]] const TempInputFile& fileFor(DatasetKind aKind);

}  // namespace bytespool::benchmarking
