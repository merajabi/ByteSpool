#pragma once

#include "Field.hpp"
#include "Types.hpp"

#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace bytespool::detail {

// Internal primitive used by MessageView after its bounds have been validated.
// aData must contain at least sizeof(TValue) bytes at its beginning.
template <FixedWidthInteger TValue>
[[nodiscard]] inline TValue loadBigEndian(Bytes aData) noexcept {
    assert(aData.size() >= sizeof(TValue));

    using UnsignedValue = std::make_unsigned_t<TValue>;
    UnsignedValue value{};
    std::memcpy(&value, aData.data(), sizeof(value));

    if constexpr (std::endian::native == std::endian::little) {
        value = std::byteswap(value);
    } else {
        static_assert(std::endian::native == std::endian::big,
                      "bytespool requires a little-endian or big-endian host");
    }

    if constexpr (FixedWidthSigned<TValue>) {
        // C++20 and later require two's-complement signed integer representation.
        return std::bit_cast<TValue>(value);
    } else {
        return value;
    }
}

}  // namespace bytespool::detail
