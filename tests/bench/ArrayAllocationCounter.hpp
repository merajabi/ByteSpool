#pragma once

#include <cstddef>

namespace bytespool::benchmarking {

struct AllocationSnapshot {
    std::size_t myCount{0};
    std::size_t myBytes{0};
};

namespace detail {
void startArrayAllocationTracking() noexcept;
void stopArrayAllocationTracking() noexcept;
[[nodiscard]] AllocationSnapshot currentAllocationSnapshot() noexcept;
void recordArrayAllocation(std::size_t aSize) noexcept;
}  // namespace detail

// Tracks array allocations only. StreamBuffer uses byte arrays for its backing
// storage, so this measures buffer allocation traffic without counting scalar
// allocations made by the benchmark framework.
class ScopedArrayAllocationTracking {
public:
    ScopedArrayAllocationTracking() noexcept {
        detail::startArrayAllocationTracking();
    }

    ScopedArrayAllocationTracking(const ScopedArrayAllocationTracking&) = delete;
    ScopedArrayAllocationTracking& operator=(const ScopedArrayAllocationTracking&) = delete;

    ~ScopedArrayAllocationTracking() {
        detail::stopArrayAllocationTracking();
    }

    [[nodiscard]] AllocationSnapshot snapshot() const noexcept {
        return detail::currentAllocationSnapshot();
    }
};

}  // namespace bytespool::benchmarking
