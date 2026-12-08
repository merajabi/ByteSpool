#include <binframe/LengthPrefixedFramer.hpp>
#include <cstdint>
using Length = binframe::Field<std::uint16_t, 2>;
using Invalid = binframe::LengthPrefixedFramer<
    Length, 2, 64, binframe::LengthMeaning::PayloadOnly>;
static_assert(sizeof(Invalid) > 0);
