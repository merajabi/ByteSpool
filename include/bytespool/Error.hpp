#pragma once

#include <cstddef>

namespace bytespool {

enum class ErrorCode {
    FrameTooLarge,
    FrameTooShort,
    InvalidFramerResult,
    UnknownType,
    MessageTooShort,
    HandlerFailed,
    TruncatedFrame,
    CallbackFailed,
    SourceFailed,
    LimitExceeded
};

inline constexpr std::size_t ErrorCodeCount = 10;
static_assert(ErrorCodeCount == static_cast<std::size_t>(ErrorCode::LimitExceeded) + 1,
              "ErrorCodeCount must follow the last enumerator; update it when adding codes");

enum class Severity { Recoverable, Fatal };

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

struct ErrorContext {
    ErrorCode myCode{};
    std::size_t myByteOffset{0};
    std::size_t myFrameIndex{0};

    friend constexpr bool operator==(const ErrorContext&, const ErrorContext&) = default;
};

}  // namespace bytespool
