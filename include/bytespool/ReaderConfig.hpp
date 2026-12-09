/**
 * @file ReaderConfig.hpp
 * @brief Reader operational parameters and capacity requirements.
 */

#pragma once

#include <cstddef>
#include <limits>
#include <stdexcept>

namespace bytespool {

/**
 * @brief Reader runtime configuration.
 * @note A StreamReader is single-use; this config is consumed at construction
 *       and not consulted again during run().
 */
struct ReaderConfig {
    std::size_t myChunkSize{1U << 20U};  ///< Input chunk size (1 MiB default) per read operation.
};

namespace detail {

/**
 * @brief Calculates the total buffer capacity required for the reader.
 * @details The buffer must hold at least one chunk + the maximum frame size
 *          to allow valid parsing over chunk boundaries.
 * @param[in] aChunkSize Requested chunk size.
 * @param[in] aMaxFrameSize Maximum allowed frame size.
 * @return Total required capacity.
 * @throws std::invalid_argument if parameters are invalid or cause overflow.
 */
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
