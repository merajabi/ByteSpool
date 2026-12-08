#include <binframe/Field.hpp>
using Invalid = binframe::CharField<0, 0>;
static_assert(Invalid::Size == 0);
