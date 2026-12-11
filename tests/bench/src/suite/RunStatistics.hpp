/**
 * @file RunStatistics.hpp
 * @brief Per-benchmark counters that are saved next to the timing numbers.
 *
 * @details Google Benchmark records time and bytes/second by itself. The extra
 *          counters here add what timing alone cannot show: allocations, buffer
 *          size and frame rate. They end up as plain numeric fields in the JSON
 *          result file, which makes them easy to compare between runs.
 *
 * @par Counters written
 * | name                            | meaning                                      |
 * |---------------------------------|----------------------------------------------|
 * | bytes_per_second                | throughput (from SetBytesProcessed)          |
 * | frames/s                        | frames delivered per second                  |
 * | allocations/iteration           | heap allocations in one reader run           |
 * | allocated_bytes/iteration       | bytes requested from the heap in one run     |
 * | peak_buffer_capacity/iteration  | largest internal buffer size in one run      |
 * | chunk_bytes, input_bytes        | the parameters of the case                   |
 */
#pragma once

#include "suite/AllocationCounter.hpp"
#include "suite/Dataset.hpp"

#include <bytespool/StreamReader.hpp>

#include <benchmark/benchmark.h>

#include <cstddef>
#include <cstdint>

namespace bytespool::benchmarking {

/**
 * @brief Records how many bytes one iteration processed, and labels the case.
 * @param[in,out] aState Benchmark state to attach the values to.
 * @param[in] aDataset Dataset whose size defines the bytes processed.
 * @note The label (dataset name) appears as "label" in the JSON file.
 */
inline void publishBytesProcessed(benchmark::State& aState, const Dataset& aDataset) {
    aState.SetBytesProcessed(static_cast<std::int64_t>(aState.iterations()) *
                             static_cast<std::int64_t>(aDataset.myBytes.size()));
    aState.SetLabel(aDataset.myName);
    aState.counters["input_bytes"] = static_cast<double>(aDataset.myBytes.size());
}

/**
 * @brief Records the frame rate (frames per second) of a benchmark.
 * @param[in,out] aState Benchmark state to attach the counter to.
 * @param[in] aDataset Dataset whose frame count is processed each iteration.
 */
inline void publishFrameRate(benchmark::State& aState, const Dataset& aDataset) {
    aState.counters["frames/s"] = benchmark::Counter(
        static_cast<double>(aDataset.myFrameCount) * static_cast<double>(aState.iterations()),
        benchmark::Counter::kIsRate);
}

/**
 * @brief Accumulates allocation and buffer statistics across benchmark iterations.
 * @details Usage: call add() after every iteration, then publish() once after the
 *          loop. The totals are divided by the iteration count when published, so
 *          the saved values are per-iteration averages.
 */
class RunStatistics {
public:
    /**
     * @brief Adds the measurements of one reader run.
     * @param[in] aAllocations Heap allocations seen during the run.
     * @param[in] aSummary Summary returned by StreamReader::run().
     */
    void add(const AllocationSnapshot& aAllocations, const RunSummary& aSummary) noexcept {
        myAllocationCount += aAllocations.myCount;
        myAllocatedBytes += aAllocations.myBytes;
        myPeakCapacity += aSummary.myPeakBufferCapacity;
    }

    /**
     * @brief Attaches every counter of a reader benchmark to the state.
     * @param[in,out] aState Benchmark state to attach counters to.
     * @param[in] aDataset Dataset that was processed.
     * @param[in] aChunkSize Reader chunk size used in the case.
     * @note Does nothing if no iteration completed (for example after SkipWithError).
     */
    void publish(benchmark::State& aState, const Dataset& aDataset,
                 std::size_t aChunkSize) const {
        const double iterations = static_cast<double>(aState.iterations());
        if (iterations <= 0.0) {
            return;
        }
        publishBytesProcessed(aState, aDataset);
        publishFrameRate(aState, aDataset);
        aState.counters["allocations/iteration"] =
            benchmark::Counter(static_cast<double>(myAllocationCount) / iterations);
        aState.counters["allocated_bytes/iteration"] =
            benchmark::Counter(static_cast<double>(myAllocatedBytes) / iterations);
        aState.counters["peak_buffer_capacity/iteration"] =
            benchmark::Counter(static_cast<double>(myPeakCapacity) / iterations);
        aState.counters["chunk_bytes"] = static_cast<double>(aChunkSize);
    }

private:
    std::size_t myAllocationCount{0};
    std::size_t myAllocatedBytes{0};
    std::size_t myPeakCapacity{0};
};

}  // namespace bytespool::benchmarking
