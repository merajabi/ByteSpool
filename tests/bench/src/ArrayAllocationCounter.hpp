#pragma once

#include <cstddef>

namespace bytespool::benchmarking {

struct AllocationSnapshot {
    std::size_t myCount{0};
    std::size_t myBytes{0};
};

void startAllocationTracking() noexcept;
void stopAllocationTracking() noexcept;
[[nodiscard]] AllocationSnapshot currentAllocationSnapshot() noexcept;

// Test-only fault injection for the isolated allocation-bound test executable.
namespace testing {
void failNextAllocationOnce() noexcept;
}

namespace detail {
void recordAllocation(std::size_t aSize) noexcept;
}

class ScopedAllocationTracking {
public:
    ScopedAllocationTracking() noexcept { startAllocationTracking(); }
    ~ScopedAllocationTracking() { stopAllocationTracking(); }

    ScopedAllocationTracking(const ScopedAllocationTracking&) = delete;
    ScopedAllocationTracking& operator=(const ScopedAllocationTracking&) = delete;

    [[nodiscard]] AllocationSnapshot snapshot() const noexcept {
        return currentAllocationSnapshot();
    }
};

}  // namespace bytespool::benchmarking
