#include "ArrayAllocationCounter.hpp"

#include <cstdlib>
#include <new>

namespace bytespool::benchmarking::detail {
namespace {

thread_local bool isTrackingArrayAllocations = false;
thread_local AllocationSnapshot allocationSnapshot{};

}  // namespace

void startArrayAllocationTracking() noexcept {
    allocationSnapshot = {};
    isTrackingArrayAllocations = true;
}

void stopArrayAllocationTracking() noexcept {
    isTrackingArrayAllocations = false;
}

AllocationSnapshot currentAllocationSnapshot() noexcept {
    return allocationSnapshot;
}

void recordArrayAllocation(std::size_t aSize) noexcept {
    if (isTrackingArrayAllocations) {
        ++allocationSnapshot.myCount;
        allocationSnapshot.myBytes += aSize;
    }
}

}  // namespace bytespool::benchmarking::detail

// StreamBuffer's make_unique_for_overwrite<std::byte[]> uses array new. This
// benchmark-only replacement counts those backing-array allocations.
void* operator new[](std::size_t aSize) {
    const std::size_t allocationSize = aSize == 0 ? 1 : aSize;
    if (void* allocation = std::malloc(allocationSize)) {
        bytespool::benchmarking::detail::recordArrayAllocation(aSize);
        return allocation;
    }
    throw std::bad_alloc{};
}

void operator delete[](void* aAllocation) noexcept {
    std::free(aAllocation);
}

void operator delete[](void* aAllocation, std::size_t) noexcept {
    std::free(aAllocation);
}
