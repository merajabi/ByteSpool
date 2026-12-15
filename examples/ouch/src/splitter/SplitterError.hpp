/**
 * @file SplitterError.hpp
 * @brief Failure categories reported by MessageSplitter, and their mapping to
 *        the library-wide bytespool::ErrorCode.
 *
 * @details The splitter has its own enum because two of its failures (a
 *          resource limit being hit) do not exist in the framing vocabulary.
 *          Keeping both translations here, next to the enum, means whoever adds
 *          a SplitterError value sees both mapping functions in the same file.
 */

#pragma once

#include <bytespool/Error.hpp>

namespace ouch {

/**
 * @brief Failure categories reported by MessageSplitter.
 *
 * FrameTooLarge/FrameTooShort mirror framer ErrorCode values; the remaining
 * values describe invalid framer output or an exceeded resource bound.
 */
enum class SplitterError {
    FrameTooLarge,        ///< Framer declared a frame larger than MaxFrameSize.
    FrameTooShort,        ///< Framer declared a frame too short to be valid.
    InvalidFramerResult,  ///< Framer output inconsistent with available bytes or limits.
    BufferLimitExceeded,  ///< Retained bytes would exceed SplitterLimits::myMaxBufferedBytes.
    TooManyStreams        ///< New pending stream would exceed SplitterLimits::myMaxPendingStreams.
};

/**
 * @brief Translate a framer ErrorCode into a SplitterError.
 * @param aCode Error code reported by the framer.
 * @return FrameTooLarge or FrameTooShort for the matching codes, otherwise
 *         InvalidFramerResult (a framer may only report framing errors, so any
 *         other code means the framer misbehaved). No throw.
 */
[[nodiscard]] constexpr SplitterError toSplitterError(bytespool::ErrorCode aCode) noexcept {
    switch (aCode) {
        case bytespool::ErrorCode::FrameTooLarge:
            return SplitterError::FrameTooLarge;
        case bytespool::ErrorCode::FrameTooShort:
            return SplitterError::FrameTooShort;
        default:
            return SplitterError::InvalidFramerResult;
    }
}

/**
 * @brief Translate a SplitterError into the library-wide bytespool::ErrorCode.
 * @param aError Splitter failure category.
 * @return The matching ErrorCode. Both resource-limit failures collapse into
 *         ErrorCode::LimitExceeded, so error statistics have one "limit" bucket.
 *         No throw.
 */
[[nodiscard]] constexpr bytespool::ErrorCode toErrorCode(SplitterError aError) noexcept {
    switch (aError) {
        case SplitterError::FrameTooLarge:
            return bytespool::ErrorCode::FrameTooLarge;
        case SplitterError::FrameTooShort:
            return bytespool::ErrorCode::FrameTooShort;
        case SplitterError::InvalidFramerResult:
            return bytespool::ErrorCode::InvalidFramerResult;
        case SplitterError::BufferLimitExceeded:
        case SplitterError::TooManyStreams:
            return bytespool::ErrorCode::LimitExceeded;
    }
    return bytespool::ErrorCode::InvalidFramerResult;
}

}  // namespace ouch

