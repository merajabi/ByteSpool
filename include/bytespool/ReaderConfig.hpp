#pragma once

#include <cstddef>
#include <limits>
#include <stdexcept>

namespace bytespool {

struct ReaderConfig {
    std::size_t myChunkSize{1U << 20U};  ///< Input chunk size per read operation.
};

namespace detail {

/// Maximum buffer size = max frame size + chunk size, with checked addition.
[[nodiscard]] inline std::size_t requiredBufferCapacity(
    std::size_t aChunkSize, std::size_t aMaxFrameSize) {
    if (aChunkSize == 0 ||
        aChunkSize > std::numeric_limits<std::size_t>::max() - aMaxFrameSize) {
        throw std::invalid_argument("invalid reader chunk size");
    }
    return aMaxFrameSize + aChunkSize;
}

}  // namespace detail
}  // namespace bytespool
