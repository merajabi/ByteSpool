/**
 * @file FrameScanner.hpp
 * @brief Interprets a framer's answer for a given run of bytes.
 *
 * @details A FramerPolicy answers "need more", "complete frame of N bytes" or
 *          "error". That answer cannot be trusted blindly: a buggy or hostile
 *          framer could return a zero-length frame (infinite loop), a frame
 *          longer than the bytes it was shown (out-of-bounds read), or keep
 *          asking for more past its own maximum (unbounded buffering). The
 *          scanner applies those checks in one place so the splitter's
 *          parsing loops can treat a ScanResult as already validated.
 */

#pragma once

#include "SplitterError.hpp"

#include <bytespool/FramerPolicy.hpp>
#include <bytespool/Types.hpp>

#include <cassert>
#include <cstddef>
#include <utility>

namespace ouch {

/**
 * @brief Validated outcome of scanning a byte run for one message.
 *
 * Mirrors bytespool::FrameResult, but its errors are SplitterError values and a
 * Complete result is guaranteed to satisfy 0 < length() <= available bytes
 * and length() <= the framer's MaxFrameSize.
 */
class ScanResult {
public:
    /// @brief Which of the three outcomes this result represents.
    enum class Kind { NeedMore, Complete, Error };

    /// @brief The bytes are a valid prefix of a message; more are required.
    [[nodiscard]] static constexpr ScanResult needMore() noexcept {
        return ScanResult{Kind::NeedMore, 0, SplitterError::InvalidFramerResult};
    }

    /// @brief A complete message of aLength bytes starts at the front of the bytes.
    [[nodiscard]] static constexpr ScanResult complete(std::size_t aLength) noexcept {
        return ScanResult{Kind::Complete, aLength, SplitterError::InvalidFramerResult};
    }

    /// @brief The bytes cannot be parsed; the stream must be discarded.
    [[nodiscard]] static constexpr ScanResult failure(SplitterError aError) noexcept {
        return ScanResult{Kind::Error, 0, aError};
    }

    /// @return true if more bytes are needed to decide.
    [[nodiscard]] constexpr bool isNeedMore() const noexcept { return myKind == Kind::NeedMore; }
    /// @return true if a complete message was found.
    [[nodiscard]] constexpr bool isComplete() const noexcept { return myKind == Kind::Complete; }
    /// @return true if scanning failed.
    [[nodiscard]] constexpr bool isError() const noexcept { return myKind == Kind::Error; }

    /// @return Size of the complete message in bytes. Requires isComplete().
    [[nodiscard]] constexpr std::size_t length() const noexcept {
        assert(isComplete());
        return myLength;
    }

    /// @return The failure category. Requires isError().
    [[nodiscard]] constexpr SplitterError error() const noexcept {
        assert(isError());
        return myError;
    }

private:
    constexpr ScanResult(Kind aKind, std::size_t aLength, SplitterError aError) noexcept
        : myKind(aKind), myLength(aLength), myError(aError) {}

    Kind myKind;
    std::size_t myLength;
    SplitterError myError;
};

/**
 * @brief Wraps a framer and validates everything it reports.
 * @tparam TFramer Framer policy (bytespool::FramerPolicy). MaxFrameSize must be
 *         greater than zero.
 *
 * The scanner is stateless apart from the framer it holds, so it is safe to
 * call repeatedly on different byte runs.
 */
template <bytespool::FramerPolicy TFramer>
class FrameScanner {
    static_assert(TFramer::MaxFrameSize > 0,
                  "a message framer must allow at least one byte");

public:
    /**
     * @brief Construct a scanner around a framer instance.
     * @param aFramer Framer policy used to find message boundaries.
     */
    explicit FrameScanner(TFramer aFramer) : myFramer(std::move(aFramer)) {}

    /**
     * @brief Look for one message at the front of a byte run.
     * @param aAvailable All bytes currently known for the stream; the candidate
     *        message starts at aAvailable[0].
     * @return
     *  - Error: the framer reported an error (mapped via toSplitterError()),
     *    or it misbehaved (see InvalidFramerResult below).
     *  - NeedMore: aAvailable is a valid, shorter-than-MaxFrameSize prefix.
     *  - Complete: a message of length() bytes, 0 < length() <= aAvailable.size().
     *
     * Reported as InvalidFramerResult: a Complete length of zero, above
     * MaxFrameSize or beyond aAvailable.size(), and a NeedMore answer when
     * aAvailable already holds MaxFrameSize bytes or more (a frame can never
     * grow past its maximum, so waiting longer cannot help). No throw.
     */
    [[nodiscard]] ScanResult scan(bytespool::Bytes aAvailable) const noexcept {
        const bytespool::FrameResult result = myFramer.frame(aAvailable);

        if (result.isError()) {
            return ScanResult::failure(toSplitterError(result.error()));
        }

        if (result.isNeedMore()) {
            if (aAvailable.size() >= TFramer::MaxFrameSize) {
                return ScanResult::failure(SplitterError::InvalidFramerResult);
            }
            return ScanResult::needMore();
        }

        const std::size_t length = result.length();
        if (length == 0 || length > TFramer::MaxFrameSize || length > aAvailable.size()) {
            return ScanResult::failure(SplitterError::InvalidFramerResult);
        }
        return ScanResult::complete(length);
    }

private:
    TFramer myFramer;  ///< Framer policy used to find message boundaries.
};

}  // namespace ouch

