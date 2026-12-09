/**
 * @file ZeroLengthCharField.cpp
 * @brief Negative compile fixture: a zero-width char field is rejected.
 *
 * @details Instantiates CharField<0, 0>. The non-zero size constraint is
 *          expected to fail this file at compile time.
 */

#include <bytespool/Field.hpp>
using Invalid = bytespool::CharField<0, 0>;
static_assert(Invalid::Size == 0);
