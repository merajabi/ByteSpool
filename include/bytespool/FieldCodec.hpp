#pragma once

#include "Endian.hpp"
#include "Field.hpp"
#include "Types.hpp"

#include <cassert>
#include <cstddef>
#include <string_view>

namespace bytespool::detail {

template <typename TField>
struct FieldCodec;

template <FixedWidthInteger TValue, std::size_t TOffset, typename TByteOrder>
struct FieldCodec<Field<TValue, TOffset, TByteOrder>> {
    [[nodiscard]] static TValue decode(Bytes aMessage) noexcept {
        assert(aMessage.size() >= TOffset + sizeof(TValue));
        return ByteOrderTraits<TByteOrder>::template load<TValue>(
            aMessage.subspan(TOffset, sizeof(TValue)));
    }
};

template <std::size_t TOffset, std::size_t TLength, char TPad>
struct FieldCodec<CharField<TOffset, TLength, TPad>> {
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
