#pragma once

#include "Error.hpp"
#include "Types.hpp"

#include <cassert>
#include <concepts>
#include <cstddef>
#include <type_traits>

namespace bytespool {

class FrameResult {
public:
    enum class Kind { NeedMore, Complete, Error };

    [[nodiscard]] static constexpr FrameResult needMore() noexcept {
        return FrameResult{Kind::NeedMore, 0, ErrorCode::InvalidFramerResult};
    }

    // A zero-length frame cannot make progress and is therefore a framer bug.
    [[nodiscard]] static constexpr FrameResult complete(std::size_t aLength) noexcept {
        if (aLength == 0) {
            return failure(ErrorCode::InvalidFramerResult);
        }
        return FrameResult{Kind::Complete, aLength, ErrorCode::InvalidFramerResult};
    }

    // Framers may report only errors that describe framing itself.
    [[nodiscard]] static constexpr FrameResult failure(ErrorCode aCode) noexcept {
        if (aCode != ErrorCode::FrameTooLarge && aCode != ErrorCode::FrameTooShort) {
            aCode = ErrorCode::InvalidFramerResult;
        }
        return FrameResult{Kind::Error, 0, aCode};
    }

    [[nodiscard]] constexpr Kind kind() const noexcept { return myKind; }
    [[nodiscard]] constexpr bool isNeedMore() const noexcept { return myKind == Kind::NeedMore; }
    [[nodiscard]] constexpr bool isComplete() const noexcept { return myKind == Kind::Complete; }
    [[nodiscard]] constexpr bool isError() const noexcept { return myKind == Kind::Error; }

    [[nodiscard]] constexpr std::size_t length() const noexcept {
        assert(isComplete());
        return myLength;
    }

    [[nodiscard]] constexpr ErrorCode error() const noexcept {
        assert(isError());
        return myError;
    }

private:
    constexpr FrameResult(Kind aKind, std::size_t aLength, ErrorCode aError) noexcept
        : myKind(aKind), myLength(aLength), myError(aError) {}

    Kind myKind;
    std::size_t myLength;
    ErrorCode myError;
};

template <typename TFramer>
concept FramerPolicy = requires(const TFramer aFramer, Bytes aData) {
    { aFramer.frame(aData) } noexcept -> std::same_as<FrameResult>;
    { TFramer::MaxFrameSize } -> std::convertible_to<std::size_t>;
};

}  // namespace bytespool
