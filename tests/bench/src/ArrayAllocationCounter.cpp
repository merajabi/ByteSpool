#include "ArrayAllocationCounter.hpp"

#include <cstdlib>
#include <new>

namespace {

thread_local bool shouldFailNextAllocation = false;

[[nodiscard]] bool consumeFailureInjection() noexcept {
    const bool shouldFail = shouldFailNextAllocation;
    shouldFailNextAllocation = false;
    return shouldFail;
}

}  // namespace

namespace bytespool::benchmarking {
namespace {

thread_local bool isTrackingAllocations = false;
thread_local AllocationSnapshot allocationSnapshot{};

}  // namespace

void startAllocationTracking() noexcept {
    allocationSnapshot = {};
    isTrackingAllocations = true;
}

void stopAllocationTracking() noexcept {
    isTrackingAllocations = false;
}

AllocationSnapshot currentAllocationSnapshot() noexcept {
    return allocationSnapshot;
}

namespace testing {

void failNextAllocationOnce() noexcept {
    ::shouldFailNextAllocation = true;
}

}  // namespace testing

namespace detail {

void recordAllocation(std::size_t aSize) noexcept {
    if (isTrackingAllocations) {
        ++allocationSnapshot.myCount;
        allocationSnapshot.myBytes += aSize;
    }
}

}  // namespace detail
}  // namespace bytespool::benchmarking

namespace {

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

void* operator new(std::size_t aSize) { return allocate(aSize); }
void* operator new[](std::size_t aSize) { return allocate(aSize); }

void operator delete(void* aAllocation) noexcept { std::free(aAllocation); }
void operator delete[](void* aAllocation) noexcept { std::free(aAllocation); }
void operator delete(void* aAllocation, std::size_t) noexcept { std::free(aAllocation); }
void operator delete[](void* aAllocation, std::size_t) noexcept { std::free(aAllocation); }

void* operator new(std::size_t aSize, std::align_val_t aAlignment) {
    return allocateAligned(aSize, static_cast<std::size_t>(aAlignment));
}
void* operator new[](std::size_t aSize, std::align_val_t aAlignment) {
    return allocateAligned(aSize, static_cast<std::size_t>(aAlignment));
}

void operator delete(void* aAllocation, std::align_val_t) noexcept { std::free(aAllocation); }
void operator delete[](void* aAllocation, std::align_val_t) noexcept { std::free(aAllocation); }
void operator delete(void* aAllocation, std::size_t, std::align_val_t) noexcept {
    std::free(aAllocation);
}
void operator delete[](void* aAllocation, std::size_t, std::align_val_t) noexcept {
    std::free(aAllocation);
}
