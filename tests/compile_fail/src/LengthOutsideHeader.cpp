/**
 * @file LengthOutsideHeader.cpp
 * @brief Negative compile fixture: the length field cannot sit outside the fixed header.
 *
 * @details Declares a uint16 length field at offset 2 while the fixed header
 *          size is 2. The offset-in-header constraint is expected to fail this
 *          file at compile time.
 */

#include <bytespool/LengthPrefixedFramer.hpp>
#include <cstdint>
using Length = bytespool::Field<std::uint16_t, 2>;
using Invalid = bytespool::LengthPrefixedFramer<Length, 2, 64, bytespool::LengthMeaning::PayloadOnly>;
static_assert(sizeof(Invalid) > 0);
