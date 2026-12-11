/**
 * @file ArrayAllocationCounter.cpp
 * @brief Replaces global operator new/delete to count allocations and inject failures.
 *
 * @details Linked only into the isolated allocation test and benchmark
 *          executables. Every allocation and deallocation goes through std::malloc
 *          and std::free, with a thread_local snapshot updated on success.
 *
 * @par Mechanism
 * The replacement operator new functions call allocate()/allocateAligned(),
 * which consume any pending fault injection, round zero-size requests to a
 * non-zero size for std::malloc, then call recordAllocation(). The matching
 * operator delete overloads simply call std::free on the pointer.
 *
 * @par Deliberate simplification
 * new_handler retries are intentionally omitted: this replacement exists for
 * measurement and fault injection, not as a production allocator. If the
 * counters must cover real allocation-failure recovery, add new_handler support
 * here first.
 */

#include "suite/AllocationCounter.hpp"

#include <cstdlib>
#include <new>

namespace {

/// Set by failNextAllocationOnce(); consumed by the next allocation on this thread.
thread_local bool shouldFailNextAllocation = false;

/**
 * @brief Reads and clears the one-shot failure flag.
 * @return true if the next allocation should fail.
 * @note Clearing happens on read, so exactly one allocation is affected.
 */
[[nodiscard]] bool consumeFailureInjection() noexcept {
    const bool shouldFail = shouldFailNextAllocation;
    shouldFailNextAllocation = false;
    return shouldFail;
}

}  // namespace

namespace bytespool::benchmarking {
namespace {

/// Whether this thread is currently recording allocations.
thread_local bool isTrackingAllocations = false;

/// Count and byte total accumulated during the active tracking window.
thread_local AllocationSnapshot allocationSnapshot{};

}  // namespace

/// Resets this thread's snapshot and begins tracking.
void startAllocationTracking() noexcept {
    allocationSnapshot = {};
    isTrackingAllocations = true;
}

/// Ends tracking on this thread; the snapshot stays available until the next start.
void stopAllocationTracking() noexcept {
    isTrackingAllocations = false;
}

/// Returns this thread's last snapshot, active or not.
AllocationSnapshot currentAllocationSnapshot() noexcept {
    return allocationSnapshot;
}

namespace testing {

/// Arms a one-shot std::bad_alloc injection for the next allocation on this thread.
void failNextAllocationOnce() noexcept {
    ::shouldFailNextAllocation = true;
}

}  // namespace testing

namespace detail {

/**
 * @brief Records one successful allocation in the active thread's snapshot.
 * @param[in] aSize Requested byte count, as passed to operator new.
 * @return none. No-op when tracking is not active.
 */
void recordAllocation(std::size_t aSize) noexcept {
    if (isTrackingAllocations) {
        ++allocationSnapshot.myCount;
        allocationSnapshot.myBytes += aSize;
    }
}

}  // namespace detail
}  // namespace bytespool::benchmarking

namespace {

/**
 * @brief Replacement allocator for non-aligned operator new.
 * @param[in] aSize Requested byte count; 0 is rounded to 1 for std::malloc.
 * @return Allocated pointer.
 * @throws std::bad_alloc if a fault was injected or std::malloc failed.
 */
void* allocate(std::size_t aSize) {
    if (consumeFailureInjection()) {
        throw std::bad_alloc{};
    }
    const std::size_t requestedSize = aSize;
    const std::size_t actualSize = aSize == 0 ? 1 : aSize;

    // This benchmark/test-only replacement intentionally omits new_handler retries.
    if (void* allocation = std::malloc(actualSize)) {
        bytespool::benchmarking::detail::recordAllocation(requestedSize);
        return allocation;
    }
    throw std::bad_alloc{};
}

/**
 * @brief Replacement allocator for over-aligned operator new.
 * @param[in] aSize Requested byte count; 0 is rounded to aAlignment.
 * @param[in] aAlignment Required alignment.
 * @return Pointer aligned to aAlignment.
 * @throws std::bad_alloc if a fault was injected, rounding overflows, or
 *         std::aligned_alloc fails.
 * @note The round-up is overflow-checked before adding the padding.
 */
void* allocateAligned(std::size_t aSize, std::size_t aAlignment) {
    if (consumeFailureInjection()) {
        throw std::bad_alloc{};
    }
    const std::size_t requestedSize = aSize;
    const std::size_t actualSize = aSize == 0 ? aAlignment : aSize;
    const std::size_t remainder = actualSize % aAlignment;
    if (remainder != 0 &&
        actualSize > static_cast<std::size_t>(-1) - (aAlignment - remainder)) {
        throw std::bad_alloc{};
    }
    const std::size_t roundedSize =
        remainder == 0 ? actualSize : actualSize + aAlignment - remainder;

    if (void* allocation = std::aligned_alloc(aAlignment, roundedSize)) {
        bytespool::benchmarking::detail::recordAllocation(requestedSize);
        return allocation;
    }
    throw std::bad_alloc{};
}

}  // namespace

/// Global replacement: sized scalar new.
void* operator new(std::size_t aSize) { return allocate(aSize); }
/// Global replacement: sized array new.
void* operator new[](std::size_t aSize) { return allocate(aSize); }

/// Global replacement: scalar delete.
void operator delete(void* aAllocation) noexcept { std::free(aAllocation); }
/// Global replacement: array delete.
void operator delete[](void* aAllocation) noexcept { std::free(aAllocation); }
/// Global replacement: sized scalar delete.
void operator delete(void* aAllocation, std::size_t) noexcept { std::free(aAllocation); }
/// Global replacement: sized array delete.
void operator delete[](void* aAllocation, std::size_t) noexcept { std::free(aAllocation); }

/// Global replacement: over-aligned scalar new.
void* operator new(std::size_t aSize, std::align_val_t aAlignment) {
    return allocateAligned(aSize, static_cast<std::size_t>(aAlignment));
}
/// Global replacement: over-aligned array new.
void* operator new[](std::size_t aSize, std::align_val_t aAlignment) {
    return allocateAligned(aSize, static_cast<std::size_t>(aAlignment));
}

/// Global replacement: over-aligned scalar delete.
void operator delete(void* aAllocation, std::align_val_t) noexcept { std::free(aAllocation); }
/// Global replacement: over-aligned array delete.
void operator delete[](void* aAllocation, std::align_val_t) noexcept { std::free(aAllocation); }
/// Global replacement: sized over-aligned scalar delete.
void operator delete(void* aAllocation, std::size_t, std::align_val_t) noexcept {
    std::free(aAllocation);
}
/// Global replacement: sized over-aligned array delete.
void operator delete[](void* aAllocation, std::size_t, std::align_val_t) noexcept {
    std::free(aAllocation);
}
