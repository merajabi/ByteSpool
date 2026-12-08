#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <type_traits>

namespace bytespool {

template <typename T>
concept FixedWidthUnsigned =
    std::same_as<T, std::uint8_t> || std::same_as<T, std::uint16_t> ||
    std::same_as<T, std::uint32_t> || std::same_as<T, std::uint64_t>;

template <typename T>
concept FixedWidthSigned =
    std::same_as<T, std::int8_t> || std::same_as<T, std::int16_t> ||
    std::same_as<T, std::int32_t> || std::same_as<T, std::int64_t>;

template <typename T>
concept FixedWidthInteger = FixedWidthUnsigned<T> || FixedWidthSigned<T>;

struct BigEndian {};

// Describes a byte range within a message.
template <typename T>
concept FieldDescriptor = requires {
    typename T::ValueType;
    { T::Offset } -> std::convertible_to<std::size_t>;
    { T::Size } -> std::convertible_to<std::size_t>;
    { T::End } -> std::convertible_to<std::size_t>;
};

template <typename TField>
concept UnsignedField =
    FieldDescriptor<TField> && FixedWidthUnsigned<typename TField::ValueType>;

template <FixedWidthInteger TValue, std::size_t TOffset, typename TByteOrder = BigEndian>
struct Field {
    static_assert(TOffset <= std::numeric_limits<std::size_t>::max() - sizeof(TValue),
                  "field end would overflow");
    static_assert(std::same_as<TByteOrder, BigEndian>,
                  "only BigEndian is implemented; add a LittleEndian trait before using it");

    using ValueType = TValue;
    using ByteOrder = TByteOrder;

    static constexpr std::size_t Offset = TOffset;
    static constexpr std::size_t Size = sizeof(TValue);
    static constexpr std::size_t End = TOffset + sizeof(TValue);
};

// Fixed-width text field. Only trailing padding is removed when read.
template <std::size_t TOffset, std::size_t TLength, char TPad = ' '>
struct CharField {
    static_assert(TLength > 0, "a CharField must not be empty");
    static_assert(TOffset <= std::numeric_limits<std::size_t>::max() - TLength,
                  "field end would overflow");

    using ValueType = std::string_view;

    static constexpr std::size_t Offset = TOffset;
    static constexpr std::size_t Size = TLength;
    static constexpr std::size_t End = TOffset + TLength;
    static constexpr char Pad = TPad;
};

namespace detail {

template <typename... TFields>
struct AreUniqueFields : std::true_type {};

template <typename TFirst, typename... TRest>
struct AreUniqueFields<TFirst, TRest...>
    : std::bool_constant<(!(std::same_as<TFirst, TRest> || ...)) &&
                         AreUniqueFields<TRest...>::value> {};

}  // namespace detail

// Describes the fields that a MessageView is allowed to access.
template <FieldDescriptor... TFields>
struct Layout {
    static_assert(sizeof...(TFields) > 0, "a Layout needs at least one field");
    static_assert(detail::AreUniqueFields<TFields...>::value,
                  "a Layout cannot contain duplicate fields");

    static constexpr std::size_t MinSize = [] {
        std::size_t result = 0;
        ((result = std::max(result, TFields::End)), ...);
        return result;
    }();

    template <typename TField>
    [[nodiscard]] static constexpr bool contains() noexcept {
        return (std::same_as<TField, TFields> || ...);
    }
};

template <typename TField, typename TLayout>
concept FieldOf = TLayout::template contains<TField>();

}  // namespace bytespool
