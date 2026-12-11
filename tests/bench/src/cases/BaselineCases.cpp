/**
 * @file BaselineCases.cpp
 * @brief Reference benchmarks that bound what the reader can achieve.
 *
 * @details A reader result alone says little. These two cases give the context:
 *          - Baseline/Memcpy is the memory-bandwidth ceiling: copying the data
 *            with no parsing at all. No reader can be faster.
 *          - Baseline/HandParser is a minimal hand-written loop over the same
 *            data. The cost of the library's abstractions is roughly
 *            Reader/NoOp minus Baseline/HandParser.
 */
#include "cases/Cases.hpp"

#include "suite/Dataset.hpp"
#include "suite/RunStatistics.hpp"
#include "suite/Registration.hpp"

#include <benchmark/benchmark.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace bytespool::benchmarking {
namespace {

/**
 * @brief Copies the whole dataset into a preallocated buffer each iteration.
 * @param[in,out] aState Benchmark state.
 * @param[in] aDataset Data to copy.
 * @details No framing and no allocation inside the loop.
 */
void runMemcpy(benchmark::State& aState, const Dataset& aDataset) {
    std::vector<std::byte> destination(aDataset.myBytes.size());
    for (auto _ : aState) {
        static_cast<void>(_);
        std::memcpy(destination.data(), aDataset.myBytes.data(), aDataset.myBytes.size());
        benchmark::DoNotOptimize(destination.data());
        benchmark::ClobberMemory();
    }
    publishBytesProcessed(aState, aDataset);
}

/**
 * @brief Walks the dataset frame by frame with a hand-written loop.
 * @param[in,out] aState Benchmark state.
 * @param[in] aDataset Data to walk.
 * @details Reads the two-byte length, checks that the frame fits, and adds the
 *          last byte of the frame to a checksum. It does about the minimum work
 *          any framing code must do, so it is the fair "no abstraction" baseline.
 */
void runHandParser(benchmark::State& aState, const Dataset& aDataset) {
    for (auto _ : aState) {
        static_cast<void>(_);
        std::size_t offset = 0;
        std::uint64_t checksum = 0;
        std::size_t frameCount = 0;
        while (offset < aDataset.myBytes.size()) {
            if (aDataset.myBytes.size() - offset < 2U) {
                aState.SkipWithError("incomplete frame header in generated dataset");
                break;
            }
            const auto high = std::to_integer<std::uint16_t>(aDataset.myBytes[offset]);
            const auto low = std::to_integer<std::uint16_t>(aDataset.myBytes[offset + 1U]);
            const std::size_t frameSize = 2U + static_cast<std::size_t>((high << 8U) | low);
            if (frameSize > aDataset.myBytes.size() - offset) {
                aState.SkipWithError("invalid frame length in generated dataset");
                break;
            }
            checksum += std::to_integer<unsigned int>(aDataset.myBytes[offset + frameSize - 1U]);
            offset += frameSize;
            ++frameCount;
        }
        if (frameCount != aDataset.myFrameCount) {
            aState.SkipWithError("hand parser frame count mismatch");
        }
        benchmark::DoNotOptimize(checksum);
        benchmark::DoNotOptimize(offset);
    }
    publishBytesProcessed(aState, aDataset);
    publishFrameRate(aState, aDataset);
}

}  // namespace

void registerBaselineCases() {
    for (const DatasetKind kind : AllDatasetKinds) {
        registerCase(caseName("Baseline", "Memcpy", kind), [kind](benchmark::State& aState) {
            runMemcpy(aState, datasetFor(kind));
        });
        registerCase(caseName("Baseline", "HandParser", kind), [kind](benchmark::State& aState) {
            runHandParser(aState, datasetFor(kind));
        });
    }
}

}  // namespace bytespool::benchmarking
