#pragma once

#include "OuchLayouts.hpp"

#include <bytespool/Dispatcher.hpp>
#include <bytespool/Error.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace ouch {

struct MessageContext {
    std::uint16_t myStreamId;
};

using MessageDispatcher = bytespool::Dispatcher<MessageTypeField, MessageContext>;
using MessageErrorCounts = std::array<std::size_t, bytespool::ErrorCodeCount>;

}  // namespace ouch
