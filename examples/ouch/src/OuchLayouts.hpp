#pragma once

#include <bytespool/Field.hpp>
#include <bytespool/LengthPrefixedFramer.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace ouch {

// Capture packet: [stream id: u16][payload length: u32][payload].
using StreamIdField = bytespool::Field<std::uint16_t, 0>;
using PayloadLengthField = bytespool::Field<std::uint32_t, 2>;

inline constexpr std::size_t PacketHeaderSize = 6;
inline constexpr std::size_t MaxPacketSize = 1U << 20U;

using PacketHeaderLayout = bytespool::Layout<StreamIdField, PayloadLengthField>;
using PacketFramer = bytespool::LengthPrefixedFramer<
    PayloadLengthField, PacketHeaderSize, MaxPacketSize,
    bytespool::LengthMeaning::PayloadOnly>;

// OUCH message: [length: u16][packet type: u8][message type: u8][body...].
using MessageLengthField = bytespool::Field<std::uint16_t, 0>;
using PacketTypeField = bytespool::Field<std::uint8_t, 2>;
using MessageTypeField = bytespool::Field<std::uint8_t, 3>;

inline constexpr std::size_t MessageLengthFieldSize = 2;
inline constexpr std::size_t MessageHeaderSize = 4;
inline constexpr std::size_t MaxMessageSize = 1024;

using MessageHeaderLayout =
    bytespool::Layout<MessageLengthField, PacketTypeField, MessageTypeField>;

// The current application model treats the length as bytes following the
// two-byte length field. Verify this against the official spec and sample
// capture before relying on it for the M8 golden comparison.
using MessageFramer = bytespool::LengthPrefixedFramer<
    MessageLengthField, MessageLengthFieldSize, MaxMessageSize,
    bytespool::LengthMeaning::PayloadOnly>;

template <typename TMessage>
concept MessageSpec = requires {
    { TMessage::TypeCode } -> std::convertible_to<char>;
    { TMessage::Size } -> std::convertible_to<std::size_t>;
    { TMessage::Name } -> std::convertible_to<std::string_view>;
};

template <typename TMessage>
concept CarriesExecutedShares = MessageSpec<TMessage> && requires {
    typename TMessage::ExecutedSharesField;
    typename TMessage::LayoutType;
};

// These sizes and field offsets are carried forward from the existing
// application model. They are not an independent wire-format verification.
struct AcceptedMessage {
    static constexpr char TypeCode = 'A';
    static constexpr std::size_t Size = 68;
    static constexpr std::string_view Name = "Accepted";
};

struct SystemEventMessage {
    static constexpr char TypeCode = 'S';
    static constexpr std::size_t Size = 13;
    static constexpr std::string_view Name = "System Event";
};

struct ReplacedMessage {
    static constexpr char TypeCode = 'U';
    static constexpr std::size_t Size = 82;
    static constexpr std::string_view Name = "Replaced";
};

struct CanceledMessage {
    static constexpr char TypeCode = 'C';
    static constexpr std::size_t Size = 31;
    static constexpr std::string_view Name = "Canceled";
};

struct ExecutedMessage {
    static constexpr char TypeCode = 'E';
    static constexpr std::size_t Size = 43;
    static constexpr std::string_view Name = "Executed";

    using ExecutedSharesField = bytespool::Field<std::uint32_t, 26>;
    using LayoutType = bytespool::Layout<ExecutedSharesField>;
};

static_assert(AcceptedMessage::Size >= MessageHeaderSize);
static_assert(SystemEventMessage::Size >= MessageHeaderSize);
static_assert(ReplacedMessage::Size >= MessageHeaderSize);
static_assert(CanceledMessage::Size >= MessageHeaderSize);
static_assert(ExecutedMessage::Size >= MessageHeaderSize);
static_assert(ExecutedMessage::LayoutType::MinSize <= ExecutedMessage::Size);
static_assert(CarriesExecutedShares<ExecutedMessage>);

template <MessageSpec... TMessages>
struct MessageList {};

// This list is the single source of truth for report order and registrations.
using AllMessages = MessageList<AcceptedMessage, SystemEventMessage,
                                ReplacedMessage, CanceledMessage,
                                ExecutedMessage>;

}  // namespace ouch
