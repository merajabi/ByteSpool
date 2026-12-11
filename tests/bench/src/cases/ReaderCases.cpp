/**
 * @file ReaderCases.cpp
 * @brief In-memory StreamReader benchmarks.
 *
 * @details Two groups of cases:
 *          1. Reader/NoOp/<dataset>/chunk_<N>: the reader's own cost over the
 *             full (dataset x chunk size) grid. This is the reference point.
 *          2. Callback-cost cases on the mixed dataset with 64 KiB chunks, each
 *             adding one kind of consumer work to the NoOp case:
 *               FieldRead            read the length through MessageView
 *               StdFunctionFieldRead the same, through a std::function
 *               Checksum             touch every payload byte
 */
#include "cases/Cases.hpp"

#include "suite/Dataset.hpp"
#include "suite/FrameCallbacks.hpp"
#include "suite/ReaderRunner.hpp"
#include "suite/Registration.hpp"
#include "suite/SuiteConfig.hpp"

#include <bytespool/StreamReader.hpp>

#include <benchmark/benchmark.h>

#include <cstddef>
#include <functional>

namespace bytespool::benchmarking {
namespace {

/**
 * @brief Registers Reader/NoOp for every dataset and chunk size.
 * @par Why this matters
 * It is the base cost of framing, buffering and iteration. All other reader
 * numbers are read as "NoOp plus something".
 */
void registerNoOpGrid() {
    for (const DatasetKind kind : AllDatasetKinds) {
        for (const std::size_t chunkSize : ReaderChunks) {
            registerCase(caseName("Reader", "NoOp", kind, chunkSize),
                         [kind, chunkSize](benchmark::State& aState) {
                const Dataset& dataset = datasetFor(kind);
                NoOpFrameCallback callback;
                runReaderLoop(aState, dataset, chunkSize, openSpanSource(dataset), callback);
            });
        }
    }
}

/**
 * @brief Registers the three callback-cost cases.
 * @details Mixed dataset and CallbackChunkSize, so only the callback differs
 *          from the corresponding Reader/NoOp case.
 */
void registerCallbackCostCases() {
    constexpr DatasetKind kind = DatasetKind::Mixed;
    constexpr std::size_t chunkSize = CallbackChunkSize;

    // Price of validated field access (MessageView::create + big-endian decode).
    registerCase(caseName("Reader", "FieldRead", kind, chunkSize),
                 [kind, chunkSize](benchmark::State& aState) {
        const Dataset& dataset = datasetFor(kind);
        HeaderFieldCallback callback;
        runReaderLoop(aState, dataset, chunkSize, openSpanSource(dataset), callback);
        auto total = callback.totalLength();
        benchmark::DoNotOptimize(total);
    });

    // Identical work, but the callback is type-erased in a std::function.
    // The difference to FieldRead is the cost of std::function.
    registerCase(caseName("Reader", "StdFunctionFieldRead", kind, chunkSize),
                 [kind, chunkSize](benchmark::State& aState) {
        const Dataset& dataset = datasetFor(kind);
        HeaderFieldCallback fieldReader;
        std::function<FrameOutcome(Bytes, const FrameInfo&)> callback{std::ref(fieldReader)};
        runReaderLoop(aState, dataset, chunkSize, openSpanSource(dataset), callback);
        auto total = fieldReader.totalLength();
        benchmark::DoNotOptimize(total);
    });

    // A consumer that reads every payload byte, as a real application would.
    registerCase(caseName("Reader", "Checksum", kind, chunkSize),
                 [kind, chunkSize](benchmark::State& aState) {
        const Dataset& dataset = datasetFor(kind);
        PayloadChecksumCallback callback;
        runReaderLoop(aState, dataset, chunkSize, openSpanSource(dataset), callback);
        auto checksum = callback.checksum();
        benchmark::DoNotOptimize(checksum);
    });
}

}  // namespace

void registerReaderCases() {
    registerNoOpGrid();
    registerCallbackCostCases();
}

}  // namespace bytespool::benchmarking
