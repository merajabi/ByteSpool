/**
 * @file FileCases.cpp
 * @brief StreamReader benchmarks that read from a file through FileSource.
 *
 * @details Same reader and no-op callback as Reader/NoOp, but the bytes come from
 *          a temporary file. Comparing File/NoOp with Reader/NoOp at the same
 *          chunk size shows what the file source and system calls cost, and
 *          which chunk size works best for files.
 *
 * @note Uses real (wall-clock) time because file reads can block. The file is
 *       normally in the OS page cache and, if the temp directory is a tmpfs, in
 *       RAM; see benchmarkFileDirectory().
 */
#include "cases/Cases.hpp"

#include "suite/Dataset.hpp"
#include "suite/FrameCallbacks.hpp"
#include "suite/ReaderRunner.hpp"
#include "suite/Registration.hpp"
#include "suite/SuiteConfig.hpp"
#include "suite/TempInputFile.hpp"

#include <benchmark/benchmark.h>

#include <cstddef>

namespace bytespool::benchmarking {

void registerFileCases() {
    for (const DatasetKind kind : AllDatasetKinds) {
        for (const std::size_t chunkSize : FileChunks) {
            registerCase(caseName("File", "NoOp", kind, chunkSize),
                         [kind, chunkSize](benchmark::State& aState) {
                const Dataset& dataset = datasetFor(kind);
                const TempInputFile& file = fileFor(kind);
                NoOpFrameCallback callback;
                runReaderLoop(aState, dataset, chunkSize, openFileSource(file), callback);
            })->UseRealTime();
        }
    }
}

}  // namespace bytespool::benchmarking
