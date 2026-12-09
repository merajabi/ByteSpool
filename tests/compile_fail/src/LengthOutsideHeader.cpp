#include <bytespool/LengthPrefixedFramer.hpp>
#include <cstdint>
using Length = bytespool::Field<std::uint16_t, 2>;
using Invalid = bytespool::LengthPrefixedFramer<Length, 2, 64, bytespool::LengthMeaning::PayloadOnly>;
static_assert(sizeof(Invalid) > 0);
