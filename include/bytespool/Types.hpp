#pragma once

#include <cstddef>
#include <span>

namespace bytespool {

using Bytes = std::span<const std::byte>;
using MutableBytes = std::span<std::byte>;

}  // namespace bytespool
