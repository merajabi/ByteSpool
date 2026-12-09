/**
 * @file FramerPolicy.hpp
 * @brief Frame parsing results, framing kinds, and framer concepts.
 */

#pragma once

#include "Error.hpp"
#include "Types.hpp"

#include <cassert>
#include <concepts>
#include <cstddef>
#include <type_traits>

namespace bytespool {

/**
 * @brief Result object returned by custom framers indicating frame boundary status.
 */
class FrameResult {
public:
    /// Classification of the framing outcome.
    enum class Kind { NeedMore, Complete, Error };

    /**
     * @brief Creates a result indicating more input bytes are required to parse a frame.
     * @return FrameResult representing NeedMore.
     */
    [[nodiscard]] static constexpr FrameResult needMore() noexcept {
        return FrameResult{Kind::NeedMore, 0, ErrorCode::InvalidFramerResult};
    }

    /**
     * @brief Creates a result indicating a complete frame of specified length has been parsed.
     * @param[in] aLength Total length of the complete frame in bytes.
     * @return FrameResult representing Complete, or error if length is zero.
     */
    [[nodiscard]] static constexpr FrameResult complete(std::size_t aLength) noexcept {
        if (aLength == 0) {
            return failure(ErrorCode::InvalidFramerResult);
        }
        return FrameResult{Kind::Complete, aLength, ErrorCode::InvalidFramerResult};
    }

    /**
     * @brief Creates a result indicating a framing error occurred.
     * @param[in] aCode Specific error code (must be framing-related).
     * @return FrameResult representing Error.
     */
    [[nodiscard]] static constexpr FrameResult failure(ErrorCode aCode) noexcept {
        if (aCode != ErrorCode::FrameTooLarge && aCode != ErrorCode::FrameTooShort) {
            aCode = ErrorCode::InvalidFramerResult;
        }
        return FrameResult{Kind::Error, 0, aCode};
    }

    /**
     * @brief Returns the underlying result kind.
     * @return FrameResult::Kind enum value.
     */
    [[nodiscard]] constexpr Kind kind() const noexcept { return myKind; }

    /**
     * @brief Checks if result indicates more bytes are needed.
     * @return true if Kind::NeedMore; false otherwise.
     */
    [[nodiscard]] constexpr bool isNeedMore() const noexcept { return myKind == Kind::NeedMore; }

    /**
     * @brief Checks if result indicates a complete frame.
     * @return true if Kind::Complete; false otherwise.
     */
    [[nodiscard]] constexpr bool isComplete() const noexcept { return myKind == Kind::Complete; }

    /**
     * @brief Checks if result indicates a framing error.
     * @return true if Kind::Error; false otherwise.
     */
    [[nodiscard]] constexpr bool isError() const noexcept { return myKind == Kind::Error; }

    /**
     * @brief Returns complete frame length.
     * @return Length in bytes.
     * @pre Result must be complete.
     */
    [[nodiscard]] constexpr std::size_t length() const noexcept {
        assert(isComplete());
        return myLength;
    }

    /**
     * @brief Returns framing error code.
     * @return ErrorCode enum value.
     * @pre Result must be error.
     */
    [[nodiscard]] constexpr ErrorCode error() const noexcept {
        assert(isError());
        return myError;
    }

private:
    constexpr FrameResult(Kind aKind, std::size_t aLength, ErrorCode aError) noexcept
        : myKind(aKind), myLength(aLength), myError(aError) {}

    Kind myKind;          ///< Outcome kind.
    std::size_t myLength;   ///< Frame length if complete.
    ErrorCode myError;      ///< Error code if error.
};

/**
 * @brief Concept verifying that a type implements the required Framer policy interface.
 * @tparam TFramer Framer policy type to inspect.
 */
template <typename TFramer>
concept FramerPolicy = requires(const TFramer aFramer, Bytes aData) {
    { aFramer.frame(aData) } noexcept -> std::same_as<FrameResult>;
    { TFramer::MaxFrameSize } -> std::convertible_to<std::size_t>;
};

}  // namespace bytespool
