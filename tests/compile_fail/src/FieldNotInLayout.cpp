/**
 * @file FieldNotInLayout.cpp
 * @brief Negative compile fixture: MessageView::get rejects a field outside the layout.
 *
 * @details Message is built from a layout containing only a byte at offset 0,
 *          then a byte at offset 1 is read through it. The FieldOf constraint on
 *          get<> is expected to fail; this file must not compile.
 */

#include <bytespool/MessageView.hpp>
#include <cstdint>
using Known = bytespool::Field<std::uint8_t, 0>;
using Unknown = bytespool::Field<std::uint8_t, 1>;
using Message = bytespool::MessageView<bytespool::Layout<Known>>;
void invalidAccess(const Message& view) { (void)view.get<Unknown>(); }
