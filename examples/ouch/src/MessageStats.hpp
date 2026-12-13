/**
 * @file MessageStats.hpp
 * @brief Per-stream collection of OUCH message statistics.
 *
 * @details Defines MessageStats, which tallies received message counts per
 *          type code and executed shares per stream. All counters use
 *          saturating arithmetic so they clamp at uint64_t max instead of
 *          wrapping.
 */

#pragma once

#include <cstdint>
#include <limits>
#include <map>

namespace ouch {

/**
 * @brief Collects and manages OUCH-specific statistics per message stream.
 *
 * Maintains message type counts and executed share totals.
 *
 * @note Counters saturate at std::numeric_limits<std::uint64_t>::max()
 *       instead of wrapping to avoid silent data loss on overflow.
 * @see StatsReporter for presentation of the collected data.
 */
class MessageStats {
public:
    /**
     * @brief Aggregated metrics for a single stream.
     */
    struct StreamTotals {
        /// Map of message type code to occurrence count.
        std::map<char, std::uint64_t> myCounts;
        /// Cumulative executed shares for the stream.
        std::uint64_t myExecutedShares{0};

        /**
         * @brief Defaulted equality comparison.
         * @return True if both totals have identical counts and shares.
         */
        friend bool operator==(const StreamTotals&, const StreamTotals&) = default;
    };

    /**
     * @brief Increments the occurrence count for a specific message type.
     *
     * @details Looks up the stream (creating it and a default StreamTotals
     *          entry when absent) and increments the count for the given type
     *          code. No return value; counts are retained in the internal map.
     *
     * @param[in] aStreamId Identifier of the stream.
     * @param[in] aTypeCode OUCH message type code character.
     *
     * @note Increments are saturating: at uint64_t max the counter is left
     *       unchanged and myHasOverflowed is set, never wrapping.
     */
    void recordMessage(std::uint16_t aStreamId, char aTypeCode) {
        auto& count = myStreams[aStreamId].myCounts[aTypeCode];
        incrementSaturating(count);
    }

    /**
     * @brief Adds executed shares to the stream's cumulative total.
     *
     * @details Looks up the stream (creating it and a default StreamTotals
     *          entry when absent) and adds the given share count. No return
     *          value; totals are retained in the internal map.
     *
     * @param[in] aStreamId Identifier of the stream.
     * @param[in] aShares Number of shares to add.
     *
     * @note Additions are saturating: the total is clamped at uint64_t max
     *       and myHasOverflowed is set when the increment would exceed it.
     */
    void addExecutedShares(std::uint16_t aStreamId, std::uint64_t aShares) {
        auto& total = myStreams[aStreamId].myExecutedShares;
        addSaturating(total, aShares);
    }

    /**
     * @brief Access the collected stream statistics.
     *
     * @details Read-only accessor; the reference is valid while this
     *          MessageStats instance is alive and not modified.
     *
     * @return Const reference to the stream-to-totals mapping.
     */
    [[nodiscard]] const std::map<std::uint16_t, StreamTotals>& streams() const noexcept {
        return myStreams;
    }

    /**
     * @brief Checks if any statistics counter has reached saturation.
     * @return True if at least one counter saturated.
     */
    [[nodiscard]] bool hasOverflowed() const noexcept { return myHasOverflowed; }

private:
    /**
     * @brief Saturating increment for a 64-bit counter.
     *
     * @details Increments the counter unless it is already at uint64_t max;
     *          in that case the value is left unchanged and the instance-wide
     *          saturation flag is set. No wrapping occurs.
     *
     * @param[in,out] aValue Reference to counter to increment.
     */
    void incrementSaturating(std::uint64_t& aValue) noexcept {
        if (aValue == std::numeric_limits<std::uint64_t>::max()) {
            myHasOverflowed = true;
            return;
        }
        ++aValue;
    }

    /**
     * @brief Saturating addition for a 64-bit counter.
     *
     * @details Adds the increment unless doing so would exceed uint64_t max;
     *          otherwise the total is clamped to uint64_t max and the
     *          instance-wide saturation flag is set. No wrapping occurs.
     *
     * @param[in,out] aValue Reference to counter to update.
     * @param[in] aIncrement Amount to add.
     */
    void addSaturating(std::uint64_t& aValue, std::uint64_t aIncrement) noexcept {
        const auto maximum = std::numeric_limits<std::uint64_t>::max();
        if (aIncrement > maximum - aValue) {
            aValue = maximum;
            myHasOverflowed = true;
            return;
        }
        aValue += aIncrement;
    }

    /// Map of stream ID to its aggregated totals.
    std::map<std::uint16_t, StreamTotals> myStreams;

    /// Set once any counter saturates; reported via hasOverflowed().
    bool myHasOverflowed{false};
};

}  // namespace ouch
