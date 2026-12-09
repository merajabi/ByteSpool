/**
 * @file EmptyLayout.cpp
 * @brief Negative compile fixture: an empty layout is rejected.
 *
 * @details Instantiates Layout<>. The emptiness constraint is expected to fail
 *          this file at compile time; it must not compile.
 */

#include <bytespool/Field.hpp>
using Invalid = bytespool::Layout<>;
static_assert(sizeof(Invalid) > 0);
