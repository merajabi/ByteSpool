#include <binframe/Field.hpp>
#include <cstddef>
#include <cstdint>
using Invalid = binframe::Field<std::uint8_t, static_cast<std::size_t>(-1)>;
static_assert(Invalid::Size > 0);
