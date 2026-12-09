/**
 * @file SpanSource.hpp
 * @brief In-memory non-owning span-based byte source.
 */

#pragma once

#include "Source.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace bytespool {

/**
 * @brief Non-owning in-memory byte source.
 * @details The referenced byte span must outlive this source instance.
 */
class SpanSource {
public:
    /**
     * @brief Constructs a source over a static byte span.
     * @param[in] aData Non-owning span of bytes to read from.
     * @param[in] aMaxReadSize Maximum chunk size allowed per read operation (defaults to max).
     * @throws std::invalid_argument if aMaxReadSize is zero.
     */
    explicit SpanSource(
        Bytes aData,
        std::size_t aMaxReadSize = std::numeric_limits<std::size_t>::max())
        : myData(aData), myMaxReadSize(aMaxReadSize) {
        if (myMaxReadSize == 0) {
            throw std::invalid_argument("maximum read size must be greater than zero");
        }
    }

    /**
     * @brief Copies up to aMaxReadSize bytes into aOutput.
     * @param[in,out] aOutput Target buffer to fill.
     * @return Number of bytes copied, or SourceError on invalid read size.
     */
    [[nodiscard]] ReadResult read(MutableBytes aOutput) noexcept {
        if (aOutput.empty()) {
            return std::unexpected(
                SourceError{SourceErrorCode::InvalidReadSize, 0});
        }
        if (myPosition == myData.size()) {
            return std::size_t{0};
        }

        const std::size_t remaining = myData.size() - myPosition;
        const std::size_t count = std::min({remaining, aOutput.size(), myMaxReadSize});
        std::memcpy(aOutput.data(), myData.data() + myPosition, count);
        myPosition += count;
        return count;
    }

private:
    Bytes myData;             ///< View of underlying byte buffer.
    std::size_t myPosition{0}; ///< Current read position offset.
    std::size_t myMaxReadSize;  ///< Constraint on bytes read per invocation.
};

/// Verify SpanSource satisfies the ByteSource concept.
static_assert(ByteSource<SpanSource>);

}  // namespace bytespool
