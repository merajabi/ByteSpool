/**
 * @file SignedLengthField.cpp
 * @brief Negative compile fixture: framing length fields must be unsigned.
 *
 * @details Uses a signed int16 as the length field. Length semantics are
 *          unsigned, so the constructor constraint is expected to fail this
 *          file at compile time.
 */

#include <bytespool/LengthPrefixedFramer.hpp>
#include <cstdint>
using SignedLength = bytespool::Field<std::int16_t, 0>;
using Invalid = bytespool::LengthPrefixedFramer<SignedLength, 2, 64, bytespool::LengthMeaning::PayloadOnly>;
static_assert(sizeof(Invalid) > 0);
