#include <binframe/Dispatcher.hpp>

#include <cstdint>

using InvalidTypeField = binframe::Field<std::uint16_t, 0>;
binframe::Dispatcher<InvalidTypeField, int> invalidDispatcher;

int main() {}
