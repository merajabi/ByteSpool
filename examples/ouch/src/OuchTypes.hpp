/**
 * @file OuchTypes.hpp
 * @brief OUCH-specific type definitions and aliases.
 * 
 * @details Provides the core OUCH types and message dispatching aliases 
 *          used throughout the OUCH protocol implementation.
 */

#pragma once

#include "OuchLayouts.hpp"

#include <bytespool/Dispatcher.hpp>
#include <bytespool/Error.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace ouch {

/**
 * @brief Contextual data for OUCH messages.
 *
 * @details Tracks metadata associated with a specific OUCH message stream.
 *          The stream ID identifies which stream the message belongs to when
 *          it is passed to the message dispatcher.
 */
struct MessageContext {
    /// Unique identifier for the stream.
    std::uint16_t myStreamId;
};

/**
 * @brief Alias for the bytespool::Dispatcher configured for OUCH message types.
 *
 * @details Dispatches OUCH messages by type field, carrying MessageContext as
 *          the per-message context.
 */
using MessageDispatcher = bytespool::Dispatcher<MessageTypeField, MessageContext>;

/**
 * @brief Alias for error count arrays tracked by bytespool.
 *
 * @details Fixed-size array indexed by bytespool::ErrorCode; one count per
 *          error code.
 */
using MessageErrorCounts = std::array<std::size_t, bytespool::ErrorCodeCount>;

}  // namespace ouch
