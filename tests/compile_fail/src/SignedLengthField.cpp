#include <bytespool/LengthPrefixedFramer.hpp>
#include <cstdint>
using SignedLength = bytespool::Field<std::int16_t, 0>;
using Invalid = bytespool::LengthPrefixedFramer<SignedLength, 2, 64, bytespool::LengthMeaning::PayloadOnly>;
static_assert(sizeof(Invalid) > 0);
