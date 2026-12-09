#include <bytespool/Field.hpp>
using Value = bytespool::Field<unsigned char, 0>;
using Invalid = bytespool::Layout<Value, Value>;
static_assert(Invalid::MinSize > 0);
