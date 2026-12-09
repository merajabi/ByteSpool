/**
 * @file FieldCodec.hpp
 * @brief Internal low-level decoders for numeric and character fields.
 */

#pragma once

#include "Endian.hpp"
#include "Field.hpp"
#include "Types.hpp"

#include <cassert>
#include <cstddef>
#include <string_view>

namespace bytespool::detail {

/**
 * @brief Template dispatcher for decoding message fields from byte buffers.
 * @tparam TField Field descriptor type to decode.
 */
template <typename TField>
struct FieldCodec;

/**
 * @brief Codec specialization for fixed-width numeric fields.
 * @tparam TValue Numeric integer type.
 * @tparam TOffset Byte offset in the message.
 * @tparam TByteOrder Endianness policy.
 */
template <FixedWidthInteger TValue, std::size_t TOffset, typename TByteOrder>
struct FieldCodec<Field<TValue, TOffset, TByteOrder>> {
    /**
     * @brief Decodes a numeric field value from message bytes.
     * @param[in] aMessage Raw message buffer containing the field.
     * @return Decoded numeric value in native endianness.
     * @pre aMessage.size() >= TOffset + sizeof(TValue).
     */
    [[nodiscard]] static TValue decode(Bytes aMessage) noexcept {
        assert(aMessage.size() >= TOffset + sizeof(TValue));
        return ByteOrderTraits<TByteOrder>::template load<TValue>(
            aMessage.subspan(TOffset, sizeof(TValue)));
    }
};

/**
 * @brief Codec specialization for fixed-width character fields with padding.
 * @tparam TOffset Byte offset in the message.
 * @tparam TLength Total width of the character field.
 * @tparam TPad Padding character stripped from trailing positions.
 */
template <std::size_t TOffset, std::size_t TLength, char TPad>
struct FieldCodec<CharField<TOffset, TLength, TPad>> {
    /**
     * @brief Decodes and trims trailing padding from a fixed character field.
     * @param[in] aMessage Raw message buffer.
     * @return A std::string_view referencing unpadded content within aMessage.
     * @pre aMessage.size() >= TOffset + TLength.
     */
    [[nodiscard]] static std::string_view decode(Bytes aMessage) noexcept {
        assert(aMessage.size() >= TOffset + TLength);
        const Bytes fieldBytes = aMessage.subspan(TOffset, TLength);
        const std::string_view value{
            reinterpret_cast<const char*>(fieldBytes.data()), fieldBytes.size()};
        const std::size_t lastNonPadding = value.find_last_not_of(TPad);
        return lastNonPadding == std::string_view::npos
                   ? value.substr(0, 0)
                   : value.substr(0, lastNonPadding + 1);
    }
};

}  // namespace bytespool::detail
