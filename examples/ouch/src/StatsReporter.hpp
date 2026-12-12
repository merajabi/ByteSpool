#pragma once

#include "MessageStats.hpp"
#include "OuchLayouts.hpp"

#include <cstdint>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

namespace ouch {

struct StatsColumn {
    char myTypeCode;
    std::string myName;
};

// Presentation is kept separate from collection so callers can choose the
// output stream and column order without changing MessageStats.
class StatsReporter {
public:
    explicit StatsReporter(std::vector<StatsColumn> aColumns)
        : myColumns(std::move(aColumns)) {}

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
    std::vector<StatsColumn> myColumns;
};

template <MessageSpec... TMessages>
[[nodiscard]] StatsReporter makeReporter(MessageList<TMessages...>) {
    return StatsReporter({StatsColumn{TMessages::TypeCode, std::string{TMessages::Name}}...});
}

}  // namespace ouch
