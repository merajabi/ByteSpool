#include <bytespool/MessageView.hpp>
#include <cstdint>
using Known = bytespool::Field<std::uint8_t, 0>;
using Unknown = bytespool::Field<std::uint8_t, 1>;
using Message = bytespool::MessageView<bytespool::Layout<Known>>;
void invalidAccess(const Message& view) { (void)view.get<Unknown>(); }
