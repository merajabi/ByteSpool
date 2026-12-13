#pragma once

#include "MessageStats.hpp"
#include "OuchLayouts.hpp"
#include "OuchTypes.hpp"

#include <bytespool/Dispatcher.hpp>
#include <bytespool/MessageView.hpp>

#include <cstdint>
#include <stdexcept>

namespace ouch {

/**
 * @brief Build a statistics-recording handler for one OUCH message kind.
 *
 * For messages satisfying CarriesExecutedShares, also reads the executed-shares
 * field and adds it to per-stream totals. Other messages only increment counts.
 *
 * Lifetime contract:
 * - Returned callable captures aStats by reference; MessageStats must outlive
 *   the dispatcher/registered handler. Dispatcher owns the callable.
 * - aMessage/aContext views are only valid for the duration of the call.
 *
 * Exception behavior:
 * - Short executed-share message (no valid view): throws std::runtime_error.
 * - Other paths do not throw locally; MessageStats recording is non-throwing
 *   for typical map operations (allocation may throw under memory pressure).
 *
 * @tparam TMessage Message specification (TypeCode, LayoutType, etc.).
 * @param aStats Stats sink; caller must keep it alive for handler lifetime.
 * @return Handler callable suitable for MessageDispatcher::on().
 */
template <MessageSpec TMessage>
[[nodiscard]] MessageDispatcher::Handler makeStatsHandler(MessageStats& aStats) {
    return [&aStats](const MessageContext& aContext, bytespool::Bytes aMessage) {
        if constexpr (CarriesExecutedShares<TMessage>) {
            const auto view = bytespool::MessageView<typename TMessage::LayoutType>::create(aMessage);
            if (!view) {
                throw std::runtime_error("executed message is shorter than its layout");
            }
            const std::uint32_t shares = view->template get<typename TMessage::ExecutedSharesField>();
            aStats.recordMessage(aContext.myStreamId, TMessage::TypeCode);
            aStats.addExecutedShares(aContext.myStreamId, shares);
        } else {
            aStats.recordMessage(aContext.myStreamId, TMessage::TypeCode);
        }
    };
}

/**
 * @brief Register statistics handlers for all messages in a MessageList.
 *
 * Registers a handler for each message type with its type code. If any registration
 * fails (duplicate type code), throws std::logic_error.
 *
 * Lifetime contract:
 * - aDispatcher must remain alive for the duration of registration and while
 *   handlers may be called.
 * - aStats must outlive all registered handlers (see makeStatsHandler docs).
 *
 * Exception behavior:
 * - On duplicate type code: throws std::logic_error.
 * - During individual registrations: propagate any handler creation exceptions.
 *
 * @tparam TMessages Variadic list of message specifications.
 * @param aDispatcher Dispatcher receiving type-code -> handler mappings.
 * @param aStats Stats sink passed to each makeStatsHandler() call.
 * @param aMessageList Parameter pack placeholder; values provide compile-time expansion.
 */
template <MessageSpec... TMessages>
void registerStatsHandlers(MessageDispatcher& aDispatcher, MessageStats& aStats, MessageList<TMessages...>) {
    const auto registerOne = [&]<MessageSpec TMessage>() {
        const auto result = aDispatcher.on(static_cast<std::uint8_t>(TMessage::TypeCode), makeStatsHandler<TMessage>(aStats));
        if (!result) {
            throw std::logic_error("could not register an OUCH message handler");
        }
    };
    (registerOne.template operator()<TMessages>(), ...);
}

}  // namespace ouch
