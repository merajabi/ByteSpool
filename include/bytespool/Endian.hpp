/**
 * @file Endian.hpp
 * @brief Endianness byte-order conversion traits and policies.
 */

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

/**
 * @brief Endianness loading helper template.
 * @tparam TByteOrder Byte order policy (e.g. BigEndian).
 */
template <typename TByteOrder>
struct ByteOrderTraits;

/**
 * @brief Big-endian byte loading specialization.
 */
template <>
struct ByteOrderTraits<BigEndian> {
    /**
     * @brief Loads a fixed-width integer from input bytes interpreting it as big-endian.
     * @tparam TValue Fixed-width integer type to load.
     * @param[in] aData Source byte span; must be at least sizeof(TValue) bytes.
     * @return The loaded integer value in native host endianness.
     * @pre aData.size() >= sizeof(TValue).
     */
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
