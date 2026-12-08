#include <binframe/Field.hpp>
using Value = binframe::Field<unsigned char, 0>;
using Invalid = binframe::Layout<Value, Value>;
static_assert(Invalid::MinSize > 0);
