#include <binframe/MessageView.hpp>
#include <cstdint>
using Known = binframe::Field<std::uint8_t, 0>;
using Unknown = binframe::Field<std::uint8_t, 1>;
using Message = binframe::MessageView<binframe::Layout<Known>>;
void invalidAccess(const Message& view) { (void)view.get<Unknown>(); }
