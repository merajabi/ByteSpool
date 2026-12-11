/**
 * @file FrameCallbacks.hpp
 * @brief The frame callbacks whose cost the benchmarks compare.
 *
 * @details The reader delivers every frame to a user callback. What the callback
 *          does changes the total cost, so each cost level is a small class:
 *          nothing, read one field, or touch every byte. The classes keep their
 *          running totals as members so the compiler cannot delete the work.
 */
#pragma once

#include "suite/SuiteConfig.hpp"

#include <bytespool/MessageView.hpp>
#include <bytespool/StreamReader.hpp>

#include <cstdint>
#include <expected>

namespace bytespool::benchmarking {

/**
 * @brief Callback that does nothing and asks for the next frame.
 * @details Measures the reader's own cost (framing, buffering, dispatch) with no
 *          consumer work on top.
 */
class NoOpFrameCallback {
public:
    /// @return Always FrameAction::Continue.
    [[nodiscard]] FrameAction operator()(Bytes, const FrameInfo&) const noexcept {
        return FrameAction::Continue;
    }
};

/**
 * @brief Callback that reads the length field through a MessageView.
 * @details Measures the price of the safe field-access path on the hot path:
 *          one bounds validation (MessageView::create) plus one big-endian decode.
 *          The decoded lengths are summed so the reads cannot be optimised away.
 */
class HeaderFieldCallback {
public:
    /**
     * @param[in] aFrame One complete frame.
     * @return Continue, or MessageTooShort if the frame cannot hold the header
     *         (which never happens for the generated datasets).
     */
    FrameOutcome operator()(Bytes aFrame, const FrameInfo&) {
        const auto view = MessageView<FrameHeaderLayout>::create(aFrame);
        if (!view) {
            return std::unexpected(FrameFailure::MessageTooShort);
        }
        myTotalLength += view->get<LengthField>();
        return FrameAction::Continue;
    }

    /// @return Sum of all length fields seen so far.
    [[nodiscard]] std::uint64_t totalLength() const noexcept { return myTotalLength; }

private:
    std::uint64_t myTotalLength{0};
};

/**
 * @brief Callback that folds every payload byte into a checksum.
 * @details Represents a realistic consumer that touches all frame data. It shows
 *          how much of the total time the consumer, and not the reader, takes.
 */
class PayloadChecksumCallback {
public:
    /// @param[in] aFrame One complete frame; every byte is read.
    FrameAction operator()(Bytes aFrame, const FrameInfo&) noexcept {
        for (const std::byte value : aFrame) {
            myChecksum = (myChecksum * 131U) + std::to_integer<unsigned int>(value);
        }
        return FrameAction::Continue;
    }

    /// @return The running checksum.
    [[nodiscard]] std::uint64_t checksum() const noexcept { return myChecksum; }

private:
    std::uint64_t myChecksum{0};
};

}  // namespace bytespool::benchmarking
