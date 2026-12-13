/**
 * @file StatsReporter.hpp
 * @brief Tabular presentation of collected OUCH message statistics.
 *
 * @details Defines StatsReporter, which renders a MessageStats snapshot as a
 *          tab-separated table on any output stream, plus the makeReporter()
 *          factory that derives column layout from the known OUCH message
 *          list.
 */

#pragma once

#include "MessageStats.hpp"
#include "OuchLayouts.hpp"

#include <cstdint>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

namespace ouch {

/**
 * @brief Metadata definition for an OUCH statistics column.
 *
 * @details Maps an OUCH message type code to the display name used as the
 *          column header.
 */
struct StatsColumn {
    /// OUCH message type code character.
    char myTypeCode;
    /// Display name for the column header.
    std::string myName;
};

/**
 * @brief Formats and prints collected message statistics.
 *
 * Decouples presentation from data collection (MessageStats), allowing
 * caller-controlled output streams and flexible column ordering.
 */
class StatsReporter {
public:
    /**
     * @brief Initializes a reporter with specific column configuration.
     *
     * @details Stores a copy of the supplied column list in the order given,
     *          which fixes the header and per-stream value order.
     *
     * @param[in] aColumns Ordered list of columns to display.
     */
    explicit StatsReporter(std::vector<StatsColumn> aColumns)
        : myColumns(std::move(aColumns)) {}

    /**
     * @brief Writes the formatted statistics table to an output stream.
     *
     * @details Emits a tab-separated header starting with "Stream", then one
     *          column per entry in myColumns (its myName), then "Executed
     *          shares". Each stream is emitted in map order with its counts,
     *          using 0 for type codes absent from that stream, and finally
     *          its executed shares. When aStats reports saturation, an
     *          additional warning line is appended. Writes only; returns void.
     *
     * @param[in,out] aOut Output stream destination.
     * @param[in] aStats Statistics source collection.
     */
    void print(std::ostream& aOut, const MessageStats& aStats) const {
        aOut << "Stream";
        for (const auto& column : myColumns) {
            aOut << '\t' << column.myName;
        }
        aOut << "\tExecuted shares\n";

        for (const auto& [streamId, totals] : aStats.streams()) {
            aOut << streamId;
            for (const auto& column : myColumns) {
                const auto count = totals.myCounts.find(column.myTypeCode);
                const std::uint64_t value =
                    count == totals.myCounts.end() ? 0 : count->second;
                aOut << '\t' << value;
            }
            aOut << '\t' << totals.myExecutedShares << '\n';
        }

        if (aStats.hasOverflowed()) {
            aOut << "Warning: one or more statistics counters saturated at uint64_t max.\n";
        }
    }

private:
    /// Ordered column layout used as the table header and value order.
    std::vector<StatsColumn> myColumns;
};

/**
 * @brief Constructs a StatsReporter configured with all known OUCH messages.
 *
 * @details Builds one StatsColumn per message in the template pack, ordered
 *          as the pack is supplied. The single (unnamed) parameter is a
 *          MessageList<TMessages...> whose value is unused; only its type
 *          parameters are used to derive the column layout.
 *
 * @tparam TMessages Pack of OUCH message definitions.
 * @return A reporter instance configured for all OUCH messages.
 */
template <MessageSpec... TMessages>
[[nodiscard]] StatsReporter makeReporter(MessageList<TMessages...>) {
    return StatsReporter({StatsColumn{TMessages::TypeCode, std::string{TMessages::Name}}...});
}

}  // namespace ouch
