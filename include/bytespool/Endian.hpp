#pragma once

#include "Field.hpp"
#include "Types.hpp"

#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

static_assert(std::endian::native == std::endian::little ||
                  std::endian::native == std::endian::big,
              "ByteSpool supports little-endian and big-endian hosts");

namespace bytespool::detail {

template <typename TByteOrder>
struct ByteOrderTraits;

template <>
struct ByteOrderTraits<BigEndian> {
    template <FixedWidthInteger TValue>
    [[nodiscard]] static TValue load(Bytes aData) noexcept {
        assert(aData.size() >= sizeof(TValue));

        using UnsignedValue = std::make_unsigned_t<TValue>;
        UnsignedValue value{};
        std::memcpy(&value, aData.data(), sizeof(value));

        if constexpr (std::endian::native == std::endian::little) {
            value = std::byteswap(value);
        }

        if constexpr (FixedWidthSigned<TValue>) {
            return std::bit_cast<TValue>(value);
        } else {
            return value;
        }
    }
};

}  // namespace bytespool::detail
