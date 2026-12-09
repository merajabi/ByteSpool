/**
 * @file Types.hpp
 * @brief Fundamental byte-span alias definitions for ByteSpool.
 */

#pragma once

#include <cstddef>
#include <span>

namespace bytespool {

/**
 * @brief Read-only byte span representing immutable binary buffers.
 */
using Bytes = std::span<const std::byte>;

/**
 * @brief Mutable byte span representing writeable memory buffers.
 */
using MutableBytes = std::span<std::byte>;

}  // namespace bytespool
