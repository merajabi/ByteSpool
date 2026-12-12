#pragma once

#include "MessageStats.hpp"
#include "OuchLayouts.hpp"
#include "OuchTypes.hpp"

#include <bytespool/Dispatcher.hpp>
#include <bytespool/MessageView.hpp>

#include <cstdint>
#include <stdexcept>

namespace ouch {

// Creates the handler for one declared message kind. The dispatcher owns the
// callable; MessageStats must outlive the registered handlers.
template <MessageSpec TMessage>
[[nodiscard]] MessageDispatcher::Handler makeStatsHandler(MessageStats& aStats) {
    return [&aStats](const MessageContext& aContext, bytespool::Bytes aMessage) {
        if constexpr (CarriesExecutedShares<TMessage>) {
            const auto view =
                bytespool::MessageView<typename TMessage::LayoutType>::create(aMessage);
            if (!view) {
                throw std::runtime_error("executed message is shorter than its layout");
            }
            const std::uint32_t shares =
                view->template get<typename TMessage::ExecutedSharesField>();
            aStats.recordMessage(aContext.myStreamId, TMessage::TypeCode);
            aStats.addExecutedShares(aContext.myStreamId, shares);
        } else {
            aStats.recordMessage(aContext.myStreamId, TMessage::TypeCode);
        }
    };
}

template <MessageSpec... TMessages>
void registerStatsHandlers(MessageDispatcher& aDispatcher, MessageStats& aStats,
                           MessageList<TMessages...>) {
    const auto registerOne = [&]<MessageSpec TMessage>() {
        const auto result = aDispatcher.on(
            static_cast<std::uint8_t>(TMessage::TypeCode),
            makeStatsHandler<TMessage>(aStats));
        if (!result) {
            throw std::logic_error("could not register an OUCH message handler");
        }
    };
    (registerOne.template operator()<TMessages>(), ...);
}

}  // namespace ouch
