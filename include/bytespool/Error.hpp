/**
 * @file Error.hpp
 * @brief Error code enumerations, severities, and error context structures.
 */

#pragma once

#include <cstddef>

namespace bytespool {

/**
 * @brief Enumeration of all error and exception conditions in ByteSpool framing and parsing.
 */
enum class ErrorCode {
    FrameTooLarge,        ///< Parsed frame exceeds maximum permitted size.
    FrameTooShort,        ///< Parsed frame is shorter than the minimum header/payload requirement.
    InvalidFramerResult,  ///< Custom framer returned an invalid or out-of-bounds frame result.
    UnknownType,          ///< Message type identifier is unrecognised.
    MessageTooShort,      ///< Message buffer is smaller than layout minimum size.
    HandlerFailed,        ///< User frame handler callback threw or reported failure.
    TruncatedFrame,       ///< Input ended mid-frame.
    CallbackFailed,       ///< Error handler callback reported failure.
    SourceFailed,         ///< Underlying byte source reported read error.
    LimitExceeded         ///< Resource or buffer limit exceeded.
};

/**
 * @brief Total count of error codes defined in ErrorCode.
 */
inline constexpr std::size_t ErrorCodeCount = 10;
static_assert(ErrorCodeCount == static_cast<std::size_t>(ErrorCode::LimitExceeded) + 1,
              "ErrorCodeCount must follow the last enumerator; update it when adding codes");

/**
 * @brief Severity level associated with an ErrorCode.
 */
enum class Severity { 
    Recoverable, ///< Error allows the processing loop to continue.
    Fatal        ///< Error terminates the processing loop.
};

/**
 * @brief Determines the operational severity of a given error code.
 * @param[in] aCode Error code to classify.
 * @return Severity::Recoverable if processing can continue; Severity::Fatal otherwise.
 */
[[nodiscard]] constexpr Severity severityOf(ErrorCode aCode) noexcept {
    switch (aCode) {
        case ErrorCode::UnknownType:
        case ErrorCode::MessageTooShort:
        case ErrorCode::HandlerFailed:
            return Severity::Recoverable;
        case ErrorCode::FrameTooLarge:
        case ErrorCode::FrameTooShort:
        case ErrorCode::InvalidFramerResult:
        case ErrorCode::TruncatedFrame:
        case ErrorCode::CallbackFailed:
        case ErrorCode::SourceFailed:
        case ErrorCode::LimitExceeded:
            return Severity::Fatal;
    }
    return Severity::Fatal;
}

/**
 * @brief Captures detailed diagnostic context when an error occurs during parsing.
 */
struct ErrorContext {
    /** @brief Specific error code. */
    ErrorCode myCode{};
    /** @brief Stream byte offset where the error was detected. */
    std::size_t myByteOffset{0};
    /** @brief Zero-based index of the frame being processed. */
    std::size_t myFrameIndex{0};

    /// Default equality comparison operator.
    friend constexpr bool operator==(const ErrorContext&, const ErrorContext&) = default;
};

}  // namespace bytespool
