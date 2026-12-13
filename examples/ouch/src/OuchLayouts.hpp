/**
 * @file OuchLayouts.hpp
 * @brief OUCH packet capture and message wire layouts.
 *
 * @details Defines the field offsets and layouts for the two framing layers of
 *          the OUCH example:
 *          - packet capture: [stream id: u16][payload length: u32][payload]
 *          - message: [length: u16][packet type: u8][message type: u8][body...]
 *          plus the per-message size specifications and the concepts/typing
 *          used to register them with the message dispatcher.
 *
 * @note The message length field is interpreted as the number of bytes that
 *       follow the two-byte length field
 *       (bytespool::LengthMeaning::PayloadOnly).
 * @warning Message sizes and field offsets below are carried forward from the
 *          prior application model. They are not an independent wire-format
 *          verification and have not been checked against the OUCH
 *          specification.
 */

#pragma once

#include <bytespool/Field.hpp>
#include <bytespool/LengthPrefixedFramer.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace ouch {

/// @brief OUCH packet capture format: [stream id: u16][payload length: u32][payload].
using StreamIdField = bytespool::Field<std::uint16_t, 0>;
using PayloadLengthField = bytespool::Field<std::uint32_t, 2>;

/// @brief Size of the OUCH packet header in bytes.
inline constexpr std::size_t PacketHeaderSize = 6;
/// @brief Maximum allowed OUCH packet size (1 MB).
inline constexpr std::size_t MaxPacketSize = 1U << 20U;

/// @brief Layout defining the fields in the OUCH packet header.
using PacketHeaderLayout = bytespool::Layout<StreamIdField, PayloadLengthField>;
/// @brief Framer for OUCH packets based on length-prefixed protocol.
using PacketFramer = bytespool::LengthPrefixedFramer<
    PayloadLengthField, PacketHeaderSize, MaxPacketSize,
    bytespool::LengthMeaning::PayloadOnly>;

/// @brief OUCH message format: [length: u16][packet type: u8][message type: u8][body...].
using MessageLengthField = bytespool::Field<std::uint16_t, 0>;
using PacketTypeField = bytespool::Field<std::uint8_t, 2>;
using MessageTypeField = bytespool::Field<std::uint8_t, 3>;

/// @brief Size of the OUCH message length field in bytes.
inline constexpr std::size_t MessageLengthFieldSize = 2;
/// @brief Size of the OUCH message header in bytes.
inline constexpr std::size_t MessageHeaderSize = 4;
/// @brief Maximum allowed OUCH message size.
inline constexpr std::size_t MaxMessageSize = 1024;

/// @brief Layout defining the fields in the OUCH message header.
using MessageHeaderLayout = bytespool::Layout<MessageLengthField, PacketTypeField, MessageTypeField>;

/**
 * @brief Framer for OUCH messages, driven by the 16-bit message length field.
 *
 * @details Bounds a single message at MaxMessageSize and takes the length as
 *          the bytes following the two-byte length field
 *          (bytespool::LengthMeaning::PayloadOnly).
 *
 * @warning The PayloadOnly reading is carried from the current application
 *          model. Verify it matches the wire-format specification.
 */
using MessageFramer = bytespool::LengthPrefixedFramer<
    MessageLengthField, MessageLengthFieldSize, MaxMessageSize,
    bytespool::LengthMeaning::PayloadOnly>;

/// @brief Concept for an OUCH message specification.
/// Requires TypeCode, Size, and Name to be defined.
template <typename TMessage>
concept MessageSpec = requires {
    { TMessage::TypeCode } -> std::convertible_to<char>;
    { TMessage::Size } -> std::convertible_to<std::size_t>;
    { TMessage::Name } -> std::convertible_to<std::string_view>;
};

/// @brief Concept for OUCH messages that contain execution share information.
template <typename TMessage>
concept CarriesExecutedShares = MessageSpec<TMessage> && requires {
    typename TMessage::ExecutedSharesField;
    typename TMessage::LayoutType;
};

// These sizes and field offsets are carried forward from the existing
// application model. They are not an independent wire-format verification.
/**
 * @brief OUCH Accepted message definition.
 *
 * @details Order accepted by the matching engine; acknowledges a new order and
 *          carries its assigned order reference.
 */
struct AcceptedMessage {
    static constexpr char TypeCode = 'A';
    static constexpr std::size_t Size = 68;
    static constexpr std::string_view Name = "Accepted";
};

/**
 * @brief OUCH System Event message definition.
 *
 * @details Administrative event with no order payload (start of day, end of
 *          day, halts). Carries only the event code and a timestamp.
 */
struct SystemEventMessage {
    static constexpr char TypeCode = 'S';
    static constexpr std::size_t Size = 13;
    static constexpr std::string_view Name = "System Event";
};

/**
 * @brief OUCH Replaced message definition.
 *
 * @details Order replaced by a new order: reports the old order reference, the
 *          new order reference, and the new price/quantity.
 */
struct ReplacedMessage {
    static constexpr char TypeCode = 'U';
    static constexpr std::size_t Size = 82;
    static constexpr std::string_view Name = "Replaced";
};

/**
 * @brief OUCH Canceled message definition.
 *
 * @details Order canceled or reduced in quantity; reports the canceled share
 *          count for the referenced order.
 */
struct CanceledMessage {
    static constexpr char TypeCode = 'C';
    static constexpr std::size_t Size = 31;
    static constexpr std::string_view Name = "Canceled";
};

/**
 * @brief OUCH Executed message definition.
 *
 * @details Execution report for a resting order: reports price, executed
 *          quantity, and the match number. Only message here that exposes its
 *          executed-shares field through a layout alias.
 */
struct ExecutedMessage {
    static constexpr char TypeCode = 'E';
    static constexpr std::size_t Size = 43;
    static constexpr std::string_view Name = "Executed";

    /// @brief Field alias for executed shares within the message.
    using ExecutedSharesField = bytespool::Field<std::uint32_t, 26>;
    /// @brief Layout defining the message structure.
    using LayoutType = bytespool::Layout<ExecutedSharesField>;
};

// Ensure all messages have at least the size of the header.
static_assert(AcceptedMessage::Size >= MessageHeaderSize);
static_assert(SystemEventMessage::Size >= MessageHeaderSize);
static_assert(ReplacedMessage::Size >= MessageHeaderSize);
static_assert(CanceledMessage::Size >= MessageHeaderSize);
static_assert(ExecutedMessage::Size >= MessageHeaderSize);
// Validate ExecutedMessage layout is within its declared size.
static_assert(ExecutedMessage::LayoutType::MinSize <= ExecutedMessage::Size);
// Validate that ExecutedMessage carries share information.
static_assert(CarriesExecutedShares<ExecutedMessage>);

/// @brief Container for a list of OUCH messages.
template <MessageSpec... TMessages>
struct MessageList {};

/// @brief List of all supported OUCH messages.
/// Single source of truth for report order and registrations.
using AllMessages = MessageList<AcceptedMessage, SystemEventMessage,
                                ReplacedMessage, CanceledMessage,
                                ExecutedMessage>;

}  // namespace ouch
