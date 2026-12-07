#pragma once

#include <cstddef>

namespace bytespool {

enum class ErrorCode {
    FrameTooLarge,
    FrameTooShort,
    UnknownType,
    MessageTooShort,
    HandlerFailed,
    TruncatedFrame,
    CallbackFailed,
    SourceFailed,
    LimitExceeded
};

inline constexpr std::size_t ErrorCodeCount = 9;

enum class Severity { Recoverable, Fatal };

// Recoverable errors preserve the frame boundary, so processing may continue.
[[nodiscard]] constexpr Severity severityOf(ErrorCode aCode) noexcept {
    switch (aCode) {
        case ErrorCode::UnknownType:
        case ErrorCode::MessageTooShort:
        case ErrorCode::HandlerFailed:
            return Severity::Recoverable;

        case ErrorCode::FrameTooLarge:
        case ErrorCode::FrameTooShort:
        case ErrorCode::TruncatedFrame:
        case ErrorCode::CallbackFailed:
        case ErrorCode::SourceFailed:
        case ErrorCode::LimitExceeded:
            return Severity::Fatal;
    }

    return Severity::Fatal;
}

struct ErrorContext {
    ErrorCode myCode;
    Severity mySeverity;
    std::size_t myByteOffset;
    std::size_t myFrameIndex;
};

}  // namespace bytespool
