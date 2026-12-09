/**
 * @file OffsetOverflow.cpp
 * @brief Negative compile fixture: an offset that overflows the layout size is rejected.
 *
 * @details Uses SIZE_MAX as the field offset; the end computation overflows and
 *          the constraint fires at compile time.
 */

#include <bytespool/Field.hpp>
#include <cstddef>
#include <cstdint>
using Invalid = bytespool::Field<std::uint8_t, static_cast<std::size_t>(-1)>;
static_assert(Invalid::Size > 0);
