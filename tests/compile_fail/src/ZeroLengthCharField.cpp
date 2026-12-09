#include <bytespool/Field.hpp>
using Invalid = bytespool::CharField<0, 0>;
static_assert(Invalid::Size == 0);
