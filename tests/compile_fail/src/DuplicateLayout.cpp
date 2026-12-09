/**
 * @file DuplicateLayout.cpp
 * @brief Negative compile fixture: a layout cannot declare the same field twice.
 *
 * @details Builds Layout<Value, Value> with Value at offset 0 twice. The
 *          duplicate-offset static_assert inside Layout is expected to fire, so
 *          this file must NOT compile - that failure is the fixture's pass
 *          condition. It is compiled separately and expected to fail.
 */

#include <bytespool/Field.hpp>
using Value = bytespool::Field<unsigned char, 0>;
using Invalid = bytespool::Layout<Value, Value>;
static_assert(Invalid::MinSize > 0);
