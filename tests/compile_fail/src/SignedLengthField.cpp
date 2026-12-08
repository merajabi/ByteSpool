#include <binframe/LengthPrefixedFramer.hpp>
#include <cstdint>
using SignedLength = binframe::Field<std::int16_t, 0>;
using Invalid = binframe::LengthPrefixedFramer<
    SignedLength, 2, 64, binframe::LengthMeaning::PayloadOnly>;
static_assert(sizeof(Invalid) > 0);
