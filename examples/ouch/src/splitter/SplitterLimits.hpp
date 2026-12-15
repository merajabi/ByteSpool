/**
 * @file SplitterLimits.hpp
 * @brief Resource bounds that keep MessageSplitter's memory use predictable.
 *
 * @details Input arrives from an untrusted network peer. Without limits, a peer
 *          could make the splitter hold unbounded memory by sending endless
 *          incomplete messages, or by opening endless stream IDs. Two separate
 *          limits are needed because they protect against different things:
 *          the byte budget bounds payload memory, the stream budget bounds the
 *          per-stream bookkeeping (map nodes, vector headers) that the byte
 *          budget does not see.
 */

#pragma once

#include <cstddef>

namespace ouch {

/**
 * @brief Resource bounds enforced by MessageSplitter.
 *
 * Two independent limits: one on total retained bytes across all streams, one
 * on how many streams may hold incomplete data at once. Exceeding either raises
 * a SplitterError through the error callback rather than growing without bound.
 */
struct SplitterLimits {
    /// @brief Total incomplete message bytes retained across all streams.
    ///        Shared by all streams, not per stream.
    std::size_t myMaxBufferedBytes;
    /// @brief Maximum number of streams holding incomplete data simultaneously.
    ///        A stream with no incomplete data costs nothing and is not counted.
    std::size_t myMaxPendingStreams;
};

/// @brief Default bounds: 1 MiB of carry-over bytes and 64 pending streams.
inline constexpr SplitterLimits DefaultSplitterLimits{1U << 20U, 64};

}  // namespace ouch

