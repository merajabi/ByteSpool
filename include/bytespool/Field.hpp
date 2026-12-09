/**
 * @file Field.hpp
 * @brief Concepts, field descriptors, fixed-width fields, text fields, and message layouts.
 */

#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <type_traits>

namespace bytespool {

/**
 * @brief Concept matching 8, 16, 32, or 64-bit unsigned fixed-width integers.
 * @tparam T Type to inspect.
 */
template <typename T>
concept FixedWidthUnsigned =
    std::same_as<T, std::uint8_t> || std::same_as<T, std::uint16_t> ||
    std::same_as<T, std::uint32_t> || std::same_as<T, std::uint64_t>;

/**
 * @brief Concept matching 8, 16, 32, or 64-bit signed fixed-width integers.
 * @tparam T Type to inspect.
 */
template <typename T>
concept FixedWidthSigned =
    std::same_as<T, std::int8_t> || std::same_as<T, std::int16_t> ||
    std::same_as<T, std::int32_t> || std::same_as<T, std::int64_t>;

/**
 * @brief Concept matching any fixed-width signed or unsigned integer.
 * @tparam T Type to inspect.
 */
template <typename T>
concept FixedWidthInteger = FixedWidthUnsigned<T> || FixedWidthSigned<T>;

/**
 * @brief Tag type indicating big-endian (network) byte order.
 */
struct BigEndian {};

/**
 * @brief Concept representing a byte range descriptor within a message layout.
 * @tparam T Type representing the field descriptor.
 */
template <typename T>
concept FieldDescriptor = requires {
    typename T::ValueType;
    { T::Offset } -> std::convertible_to<std::size_t>;
    { T::Size } -> std::convertible_to<std::size_t>;
    { T::End } -> std::convertible_to<std::size_t>;
};

/**
 * @brief Concept matching field descriptors whose underlying value is unsigned fixed-width.
 * @tparam TField Field descriptor type.
 */
template <typename TField>
concept UnsignedField =
    FieldDescriptor<TField> && FixedWidthUnsigned<typename TField::ValueType>;

/**
 * @brief Represents a fixed-width numeric field positioned within a message layout.
 * @tparam TValue Underlying fixed-width integer value type.
 * @tparam TOffset Byte offset from the start of the message.
 * @tparam TByteOrder Byte order policy (defaults to BigEndian).
 */
template <FixedWidthInteger TValue, std::size_t TOffset, typename TByteOrder = BigEndian>
struct Field {
    static_assert(TOffset <= std::numeric_limits<std::size_t>::max() - sizeof(TValue),
                  "field end would overflow");
    static_assert(std::same_as<TByteOrder, BigEndian>,
                  "only BigEndian is implemented; add a LittleEndian trait before using it");

    using ValueType = TValue;       ///< Stored numeric value type.
    using ByteOrder = TByteOrder;   ///< Endianness byte order policy.

    static constexpr std::size_t Offset = TOffset;       ///< Starting byte offset.
    static constexpr std::size_t Size = sizeof(TValue);    ///< Size in bytes.
    static constexpr std::size_t End = TOffset + sizeof(TValue); ///< Ending byte offset (exclusive).
};

/**
 * @brief Represents a fixed-width text character field with optional padding.
 * @tparam TOffset Byte offset from start of message.
 * @tparam TLength Length of text field in bytes.
 * @tparam TPad Character used for trailing padding (defaults to space).
 */
template <std::size_t TOffset, std::size_t TLength, char TPad = ' '>
struct CharField {
    static_assert(TLength > 0, "a CharField must not be empty");
    static_assert(TOffset <= std::numeric_limits<std::size_t>::max() - TLength,
                  "field end would overflow");

    using ValueType = std::string_view; ///< Value type exposed via message view.

    static constexpr std::size_t Offset = TOffset;       ///< Starting byte offset.
    static constexpr std::size_t Size = TLength;         ///< Fixed length in bytes.
    static constexpr std::size_t End = TOffset + TLength; ///< Ending byte offset (exclusive).
    static constexpr char Pad = TPad;                    ///< Trailing padding character.
};

namespace detail {

/**
 * @brief Helper trait checking whether a parameter pack contains unique field types.
 * @tparam TFields List of field types.
 */
template <typename... TFields>
struct AreUniqueFields : std::true_type {};

/**
 * @brief Recursive case for unique field check.
 */
template <typename TFirst, typename... TRest>
struct AreUniqueFields<TFirst, TRest...>
    : std::bool_constant<(!(std::same_as<TFirst, TRest> || ...)) && AreUniqueFields<TRest...>::value> {};

}  // namespace detail

/**
 * @brief Describes the layout collection of unique fields that a MessageView may access.
 * @tparam TFields Variadic list of field descriptor types.
 */
template <FieldDescriptor... TFields>
struct Layout {
    static_assert(sizeof...(TFields) > 0, "a Layout needs at least one field");
    static_assert(detail::AreUniqueFields<TFields...>::value,
                  "a Layout cannot contain duplicate fields");

    /**
     * @brief Minimum message size in bytes required to satisfy all constituent fields.
     */
    static constexpr std::size_t MinSize = [] {
        std::size_t result = 0;
        ((result = std::max(result, TFields::End)), ...);
        return result;
    }();

    /**
     * @brief Checks whether a given field descriptor type is part of this layout.
     * @tparam TField Field descriptor to query.
     * @return true if TField is present in the layout; false otherwise.
     */
    template <typename TField>
    [[nodiscard]] static constexpr bool contains() noexcept {
        return (std::same_as<TField, TFields> || ...);
    }
};

/**
 * @brief Concept verifying that a field descriptor is contained within a message layout.
 * @tparam TField Field descriptor type.
 * @tparam TLayout Layout type.
 */
template <typename TField, typename TLayout>
concept FieldOf = TLayout::template contains<TField>();

}  // namespace bytespool
