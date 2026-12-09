#pragma once

#include "Error.hpp"
#include "Types.hpp"

#include <concepts>
#include <cstddef>
#include <expected>
#include <type_traits>

namespace bytespool {

/// Callback action result indicating whether to continue or abort parsing.
enum class FrameAction { Continue, Stop };
/// Error callback result indicating whether to continue or abort after an error.
enum class ErrorAction { Continue, Stop };

/// Failures a frame callback may report; the frame boundary stays known.
enum class FrameFailure { UnknownType, MessageTooShort, HandlerFailed };
/// Outcome of frame processing by a user callback.
using FrameOutcome = std::expected<FrameAction, FrameFailure>;

[[nodiscard]] constexpr ErrorCode toErrorCode(FrameFailure aFailure) noexcept {
    switch (aFailure) {
        case FrameFailure::UnknownType:     return ErrorCode::UnknownType;
        case FrameFailure::MessageTooShort: return ErrorCode::MessageTooShort;
        case FrameFailure::HandlerFailed:   return ErrorCode::HandlerFailed;
    }
    return ErrorCode::HandlerFailed;
}

/// Diagnostic information about a delivered frame.
struct FrameInfo {
    std::size_t myIndex{0};
    std::size_t myByteOffset{0};

    friend constexpr bool operator==(const FrameInfo&, const FrameInfo&) = default;
};

// OnFrame: FrameOutcome(Bytes frame, const FrameInfo&)
template <typename TCallback>
concept FrameCallback =
    std::invocable<TCallback&, Bytes, const FrameInfo&> &&
    std::convertible_to<
        std::invoke_result_t<TCallback&, Bytes, const FrameInfo&>, FrameOutcome>;

// OnError: ErrorAction(const ErrorContext&)
template <typename TCallback>
concept ErrorCallback =
    std::invocable<TCallback&, const ErrorContext&> &&
    std::convertible_to<std::invoke_result_t<TCallback&, const ErrorContext&>, ErrorAction>;

}  // namespace bytespool
