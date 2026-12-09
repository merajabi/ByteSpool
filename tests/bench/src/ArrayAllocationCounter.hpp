/**
 * @file ArrayAllocationCounter.hpp
 * @brief Instrumentation for counting allocations in the isolated allocation
 *        test and benchmark executables.
 *
 * @details These helpers are compiled only into binaries that replace the
 *          global operator new; production code has no dependency on them.
 *          All state is thread_local, so tracking in one thread does not see
 *          allocations from another.
 */

#pragma once

#include <cstddef>

namespace bytespool::benchmarking {

/**
 * @brief Count and byte total of allocations observed during a tracking window.
 */
struct AllocationSnapshot {
    std::size_t myCount{0};  ///< Number of allocations observed.
    std::size_t myBytes{0};  ///< Sum of requested byte sizes (not actual sizes).
};

/// Starts tracking on the calling thread and resets its snapshot to zero.
void startAllocationTracking() noexcept;

/// Stops tracking on the calling thread; the last snapshot remains readable.
void stopAllocationTracking() noexcept;

/// Returns the calling thread's snapshot, whether or not tracking is active.
[[nodiscard]] AllocationSnapshot currentAllocationSnapshot() noexcept;

/**
 * @brief Test-only fault injection, isolated in namespace testing.
 * @details Makes the next allocation on the calling thread throw std::bad_alloc.
 *          Used only by the allocation-bound test executable.
 */
namespace testing {
void failNextAllocationOnce() noexcept;
}  // namespace testing

/**
 * @brief Implementation hook called by the replaced operator new.
 * @details Declared in namespace detail to keep it out of the public surface.
 */
namespace detail {
void recordAllocation(std::size_t aSize) noexcept;
}  // namespace detail

/**
 * @brief RAII tracking window for the calling thread.
 *
 * @details Starts tracking on construction and stops on destruction, so an
 *          exception or early return cannot leave tracking enabled.
 *
 * @par Why this matters
 * Benchmarks measure allocations per iteration; wrapping each iteration in a
 * scoped window is what makes that number meaningful.
 */
class ScopedAllocationTracking {
public:
    /// Starts allocation tracking on the calling thread.
    ScopedAllocationTracking() noexcept { startAllocationTracking(); }

    /// Stops allocation tracking on the calling thread.
    ~ScopedAllocationTracking() { stopAllocationTracking(); }

    ScopedAllocationTracking(const ScopedAllocationTracking&) = delete;
    ScopedAllocationTracking& operator=(const ScopedAllocationTracking&) = delete;

    /// Returns the snapshot captured since construction.
    [[nodiscard]] AllocationSnapshot snapshot() const noexcept {
        return currentAllocationSnapshot();
    }
};

}  // namespace bytespool::benchmarking
