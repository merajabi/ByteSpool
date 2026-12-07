#pragma once

#include "Source.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace bytespool {

// Non-owning in-memory source. The referenced bytes must outlive the source.
class SpanSource {
public:
    explicit SpanSource(
        Bytes aData,
        std::size_t aMaxReadSize = std::numeric_limits<std::size_t>::max())
        : myData(aData), myMaxReadSize(aMaxReadSize) {
        if (myMaxReadSize == 0) {
            throw std::invalid_argument("maximum read size must be greater than zero");
        }
    }

    [[nodiscard]] ReadResult read(MutableBytes aOutput) noexcept {
        if (aOutput.empty()) {
            return std::unexpected(
                SourceError{SourceErrorCode::InvalidReadSize, 0});
        }

        if (myPosition == myData.size()) {
            return std::size_t{0};
        }

        const std::size_t remaining = myData.size() - myPosition;
        const std::size_t count =
            std::min({remaining, aOutput.size(), myMaxReadSize});

        std::memmove(aOutput.data(), myData.data() + myPosition, count);
        myPosition += count;
        return count;
    }

private:
    Bytes myData;
    std::size_t myPosition{0};
    std::size_t myMaxReadSize;
};

static_assert(ByteSource<SpanSource>);

}  // namespace bytespool
