#pragma once

#include "Error.hpp"

#include <cstddef>
#include <expected>
#include <span>

namespace bytespool {

using Bytes = std::span<const std::byte>;
using MutableBytes = std::span<std::byte>;

enum class FrameAction { Continue, Stop };
enum class ErrorAction { Continue, Stop };

// Returned by the StreamReader OnFrame callback.
using FrameOutcome = std::expected<FrameAction, ErrorCode>;

}  // namespace bytespool
