/**
 * @file Callbacks.hpp
 * @brief Concepts and types for frame processing and error handling callbacks.
 */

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

/**
 * @brief Maps non-system framing errors to top-level ErrorCodes.
 *
 * @param[in] aFailure The framing-specific failure reason.
 * @return Corresponding ErrorCode.
 */
[[nodiscard]] constexpr ErrorCode toErrorCode(FrameFailure aFailure) noexcept {
    switch (aFailure) {
        case FrameFailure::UnknownType:     return ErrorCode::UnknownType;
        case FrameFailure::MessageTooShort: return ErrorCode::MessageTooShort;
        case FrameFailure::HandlerFailed:   return ErrorCode::HandlerFailed;
    }
    return ErrorCode::HandlerFailed;
}

/**
 * @brief Diagnostic information about a delivered frame.
 */
struct FrameInfo {
    std::size_t myIndex{0};       ///< Sequential frame index.
    std::size_t myByteOffset{0};  ///< Byte offset in the stream where the frame begins.

    /// Default equality comparison.
    friend constexpr bool operator==(const FrameInfo&, const FrameInfo&) = default;
};

/**
 * @brief Concept verifying a callback type handles frame processing outcomes.
 *
 * Checks that the callback is invocable with frame bytes and info, and returns
 * a FrameOutcome.
 *
 * @tparam TCallback The callback type to verify.
 */
template <typename TCallback>
concept FrameCallback =
    std::invocable<TCallback&, Bytes, const FrameInfo&> &&
    std::convertible_to<
        std::invoke_result_t<TCallback&, Bytes, const FrameInfo&>, FrameOutcome>;

/**
 * @brief Concept verifying a callback type handles error conditions.
 *
 * Checks that the callback is invocable with an error context and returns
 * an ErrorAction.
 *
 * @tparam TCallback The callback type to verify.
 */
template <typename TCallback>
concept ErrorCallback =
    std::invocable<TCallback&, const ErrorContext&> &&
    std::convertible_to<std::invoke_result_t<TCallback&, const ErrorContext&>, ErrorAction>;

}  // namespace bytespool
