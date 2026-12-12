#pragma once

#include <cstdint>
#include <limits>
#include <map>

namespace ouch {

// Collects per-stream counts. Counters saturate at uint64_t max rather than
// wrapping and silently producing a smaller result.
class MessageStats {
public:
    struct StreamTotals {
        std::map<char, std::uint64_t> myCounts;
        std::uint64_t myExecutedShares{0};

        friend bool operator==(const StreamTotals&, const StreamTotals&) = default;
    };

    void recordMessage(std::uint16_t aStreamId, char aTypeCode) {
        auto& count = myStreams[aStreamId].myCounts[aTypeCode];
        incrementSaturating(count);
    }

    void addExecutedShares(std::uint16_t aStreamId, std::uint64_t aShares) {
        auto& total = myStreams[aStreamId].myExecutedShares;
        addSaturating(total, aShares);
    }

    [[nodiscard]] const std::map<std::uint16_t, StreamTotals>& streams() const noexcept {
        return myStreams;
    }

    [[nodiscard]] bool hasOverflowed() const noexcept { return myHasOverflowed; }

private:
    void incrementSaturating(std::uint64_t& aValue) noexcept {
        if (aValue == std::numeric_limits<std::uint64_t>::max()) {
            myHasOverflowed = true;
            return;
        }
        ++aValue;
    }

    void addSaturating(std::uint64_t& aValue, std::uint64_t aIncrement) noexcept {
        const auto maximum = std::numeric_limits<std::uint64_t>::max();
        if (aIncrement > maximum - aValue) {
            aValue = maximum;
            myHasOverflowed = true;
            return;
        }
        aValue += aIncrement;
    }

    std::map<std::uint16_t, StreamTotals> myStreams;
    bool myHasOverflowed{false};
};

}  // namespace ouch
