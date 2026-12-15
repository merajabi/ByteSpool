/**
 * @file OuchSplitterTest.cpp
 * @brief Tests for message reassembly and limit enforcement in
 *        ouch::MessageSplitter.
 *
 * The splitter sits between the packet framer and the message dispatcher, so
 * its contract is narrow but load-bearing: hand every complete message to the
 * consumer exactly once, in arrival order per stream, and never grow state
 * without bound when a peer sends garbage or stops mid-frame. These tests pin
 * that contract on the public feed()/resetStream()/resetAll() surface plus the
 * bufferedBytes()/pendingStreams() introspection used to observe carry-over.
 */

#include "OuchLayouts.hpp"
#include "OuchSplitter.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

namespace {

using Splitter = ouch::MessageSplitter<ouch::MessageFramer>;

/// @brief Narrows an integer literal to std::byte for readable payloads.
/// @param aValue Byte value; caller guarantees it fits in 8 bits.
std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

/// @brief Builds one complete, well-formed OUCH message ready to be fed.
///
/// Layout produced: `[u16 length][u8 packet type][u8 message type][body]`.
/// The length prefix counts everything *after* the two length bytes
/// (LengthMeaning::PayloadOnly in OuchLayouts.hpp), i.e. packet type + message
/// type + body, which is why the buffer is `payloadSize + 2` bytes long.
///
/// @param aType Message type discriminator ('A', 'E', 'S', ...).
/// @param aBodySize Number of body bytes after the message type byte.
/// @return Message bytes whose size equals 4 + aBodySize.
std::vector<std::byte> makeMessage(char aType, std::size_t aBodySize = 0) {
    const std::size_t payloadSize = 2 + aBodySize; // packet type + message type + body
    std::vector<std::byte> message(payloadSize + 2, byte(0));
    message[0] = byte(static_cast<unsigned int>((payloadSize >> 8U) & 0xFFU));
    message[1] = byte(static_cast<unsigned int>(payloadSize & 0xFFU));
    message[2] = byte(1); // packet type
    message[3] = byte(static_cast<unsigned char>(aType));
    return message;
}

/// @brief Concatenates aSource onto aTarget.
///
/// Keeps multi-message payload construction in the tests explicit instead of
/// hiding it behind an insert expression at every call site.
void append(std::vector<std::byte>& aTarget, const std::vector<std::byte>& aSource) {
    aTarget.insert(aTarget.end(), aSource.begin(), aSource.end());
}


/// @test EmitsMultipleCompleteMessagesFromOnePayload
/// Scenario: a single payload carries two back-to-back complete messages.
/// Arrange: build a 4-byte 'A' message and an 8-byte 'E' message, append them.
/// Act: feed the combined payload once on stream 7.
/// Assert: both messages arrive in order, byte-identical, no errors, and
///         bufferedBytes() is 0.
/// Behaviour: one feed drains every complete frame in the payload, not just
///            the first.
/// Concern: the framing loop must advance by the declared length and stop on
///          the first incomplete frame; leftover carry-over here would corrupt
///          the next, unrelated feed.
TEST(OuchMessageSplitter, EmitsMultipleCompleteMessagesFromOnePayload) {
    Splitter splitter(ouch::DefaultSplitterLimits);
    const auto first = makeMessage('A');
    const auto second = makeMessage('E', 4);
    std::vector<std::byte> payload;
    append(payload, first);
    append(payload, second);

    std::vector<std::vector<std::byte>> received;
    std::vector<ouch::SplitterError> errors;
    splitter.feed(7, payload,
        [&](bytespool::Bytes aMessage) {
            received.emplace_back(aMessage.begin(), aMessage.end());
        },
        [&](ouch::SplitterError aError) { errors.push_back(aError); });

    EXPECT_EQ(received.size(), 2U);
    EXPECT_EQ(received[0], first);
    EXPECT_EQ(received[1], second);
    EXPECT_TRUE(errors.empty());
    EXPECT_EQ(splitter.bufferedBytes(), 0U);
}

/// @test DeliversContiguousMessagesWithoutCopying
/// Scenario: two complete messages already contiguous in the caller's buffer.
/// Arrange: build two zero-body messages and append them into one vector.
/// Act: feed once on stream 1, recording each delivered message's data pointer.
/// Assert: message 1 points at payload.data(), message 2 at
///         payload.data() + first.size().
/// Behaviour: messages that need no reassembly are handed out as views into
///            the caller's memory (zero copy).
/// Concern: this is the hot path for a well-behaved peer — a refactor that
///          copy-assembles everything would silently regress throughput here,
///          and the pointer assertions are the only thing that catches it.
TEST(OuchMessageSplitter, DeliversContiguousMessagesWithoutCopying) {
    Splitter splitter(ouch::DefaultSplitterLimits);
    const auto first = makeMessage('A');
    const auto second = makeMessage('S');
    std::vector<std::byte> payload;
    append(payload, first);
    append(payload, second);

    std::vector<const std::byte*> messageStarts;
    splitter.feed(1, payload,
        [&](bytespool::Bytes aMessage) { messageStarts.push_back(aMessage.data()); },
        [](ouch::SplitterError) {});

    ASSERT_EQ(messageStarts.size(), 2U);
    EXPECT_EQ(messageStarts[0], payload.data());
    EXPECT_EQ(messageStarts[1], payload.data() + first.size());
}

/// @test ReassemblesSplitLengthPrefix
/// Scenario: the feed boundary falls inside the 2-byte length prefix, so the
///           frame size is not yet known.
/// Arrange: feed byte 0 of a message, then the remaining bytes.
/// Act: two feed() calls on stream 10.
/// Assert: after the first feed exactly 1 byte is buffered and nothing is
///         delivered; after the second, exactly the original message is
///         delivered, no errors, buffer empty.
/// Behaviour: a partial prefix is retained verbatim and re-parsed together
///            with the new payload.
/// Concern: the buffered prefix must be prepended, not replaced — a naive
///          "store latest payload" implementation would lose byte 0.
TEST(OuchMessageSplitter, ReassemblesSplitLengthPrefix) {
    Splitter splitter(ouch::DefaultSplitterLimits);
    const auto message = makeMessage('A');
    std::vector<std::vector<std::byte>> received;
    std::vector<ouch::SplitterError> errors;

    splitter.feed(10, bytespool::Bytes{message.data(), 1},
        [&](bytespool::Bytes aMessage) {
            received.emplace_back(aMessage.begin(), aMessage.end());
        },
        [&](ouch::SplitterError aError) { errors.push_back(aError); });

    ASSERT_EQ(splitter.bufferedBytes(), 1U);
    splitter.feed(10, bytespool::Bytes{message.data() + 1, message.size() - 1},
        [&](bytespool::Bytes aMessage) {
            received.emplace_back(aMessage.begin(), aMessage.end());
        },
        [&](ouch::SplitterError aError) { errors.push_back(aError); });

    EXPECT_EQ(received, (std::vector<std::vector<std::byte>>{message}));
    EXPECT_TRUE(errors.empty());
    EXPECT_EQ(splitter.bufferedBytes(), 0U);
}

/// @test ReassemblesSplitMessageBody
/// Scenario: the feed boundary falls inside the message body (split at byte 6,
///           i.e. 2 bytes into the body).
/// Arrange: build an 'E' message with an 8-byte body, feed bytes [0, 6).
/// Act: feed bytes [6, size) on the same stream.
/// Assert: exactly 6 bytes buffered after the first feed; the single original
///         message delivered after the second; no errors; buffer empty.
/// Behaviour: header-driven reassembly works past the fixed header, using the
///            length prefix to know how much body is still missing.
/// Concern: the carry-over copy path must preserve the already-seen header
///          bytes so the delivered message stays byte-identical to the input.
TEST(OuchMessageSplitter, ReassemblesSplitMessageBody) {
    Splitter splitter(ouch::DefaultSplitterLimits);
    const auto message = makeMessage('E', 8);
    const std::size_t splitAt = 6;
    std::vector<std::vector<std::byte>> received;
    std::vector<ouch::SplitterError> errors;

    splitter.feed(11, bytespool::Bytes{message.data(), splitAt},
        [&](bytespool::Bytes aMessage) {
            received.emplace_back(aMessage.begin(), aMessage.end());
        },
        [&](ouch::SplitterError aError) { errors.push_back(aError); });
    EXPECT_EQ(splitter.bufferedBytes(), splitAt);

    splitter.feed(11, bytespool::Bytes{message.data() + splitAt, message.size() - splitAt},
        [&](bytespool::Bytes aMessage) {
            received.emplace_back(aMessage.begin(), aMessage.end());
        },
        [&](ouch::SplitterError aError) { errors.push_back(aError); });

    EXPECT_EQ(received, (std::vector<std::vector<std::byte>>{message}));
    EXPECT_TRUE(errors.empty());
    EXPECT_EQ(splitter.bufferedBytes(), 0U);
}

/// @test KeepsInterleavedStreamsIndependentAndSorted
/// Scenario: two streams are mid-frame at the same time, fed out of order.
/// Arrange: feed 1 byte of stream 8's message, then 2 bytes of stream 3's.
/// Act: inspect pendingStreams(); then complete stream 3 first, stream 8 last.
/// Assert: pendingStreams() == {{3, 2}, {8, 1}} (ascending stream id with exact
///         pending byte counts); each message is delivered intact once its
///         remainder arrives; nothing pending or buffered afterwards.
/// Behaviour: carry-over is per-stream keyed by stream id, and the completion
///            order of the messages follows feed order, not stream id.
/// Concern: sharing one buffer across streams would splice bytes from
///          different peers into a single corrupt message, and unordered
///          iteration would make the introspection API non-deterministic.
TEST(OuchMessageSplitter, KeepsInterleavedStreamsIndependentAndSorted) {
    Splitter splitter(ouch::DefaultSplitterLimits);
    const auto stream3 = makeMessage('A');
    const auto stream8 = makeMessage('S');
    std::vector<std::vector<std::byte>> received;

    splitter.feed(8, bytespool::Bytes{stream8.data(), 1},
        [&](bytespool::Bytes aMessage) { received.emplace_back(aMessage.begin(), aMessage.end()); },
        [](ouch::SplitterError) {});
    splitter.feed(3, bytespool::Bytes{stream3.data(), 2},
        [&](bytespool::Bytes aMessage) { received.emplace_back(aMessage.begin(), aMessage.end()); },
        [](ouch::SplitterError) {});

    EXPECT_EQ(splitter.pendingStreams(), (std::vector<ouch::PendingStream>{{3, 2}, {8, 1}}));

    splitter.feed(3, bytespool::Bytes{stream3.data() + 2, stream3.size() - 2},
        [&](bytespool::Bytes aMessage) { received.emplace_back(aMessage.begin(), aMessage.end()); },
        [](ouch::SplitterError) {});
    splitter.feed(8, bytespool::Bytes{stream8.data() + 1, stream8.size() - 1},
        [&](bytespool::Bytes aMessage) { received.emplace_back(aMessage.begin(), aMessage.end()); },
        [](ouch::SplitterError) {});

    ASSERT_EQ(received.size(), 2U);
    EXPECT_EQ(received[0], stream3);
    EXPECT_EQ(received[1], stream8);
    EXPECT_TRUE(splitter.pendingStreams().empty());
    EXPECT_EQ(splitter.bufferedBytes(), 0U);
}

/// @test InvalidLengthDiscardsOnlyAffectedStream
/// Scenario: one stream announces a frame above MaxMessageSize while another
///           stream is healthy.
/// Arrange: feed 0x04 then 0x01 on stream 2 (length 0x0401 = 1025 > 1024),
///          then a complete 'S' message on stream 9.
/// Act: three feed() calls across two streams.
/// Assert: exactly one error, FrameTooLarge; the healthy stream still delivers
///         its message; nothing buffered.
/// Behaviour: a framing error is scoped to the offending stream and reported
///            through the error callback instead of throwing or poisoning the
///            splitter.
/// Concern: a corrupt length is the classic way to make a parser read
///          attacker-chosen amounts of memory; discarding the stream bounds
///          the damage to one peer.
TEST(OuchMessageSplitter, InvalidLengthDiscardsOnlyAffectedStream) {
    Splitter splitter(ouch::DefaultSplitterLimits);
    const std::array firstByte{byte(0x04)};
    const std::array invalidRemainder{byte(0x01)}; // length 1025 > configured maximum
    const auto otherStream = makeMessage('S');
    std::vector<ouch::SplitterError> errors;
    std::size_t otherStreamMessages = 0;

/*
What happens (evidence)

include/bytespool/Endian.hpp:43-49 — ByteOrderTraits<BigEndian>::load<TValue>(Bytes aData) asserts aData.size() >= sizeof(TValue) then does std::memcpy(&value, aData.data(), sizeof(value)) (2 bytes for uint16_t). No runtime size guard in Release (assert compiles out under NDEBUG).
include/bytespool/LengthPrefixedFramer.hpp:48-60 — frame() guards first: if (aData.size() < HeaderSize) return needMore(); (HeaderSize=2 for this framer). Only after that it builds MessageView<LengthLayout> and reads length via get<TLengthField>() -> FieldCodec::decode -> ByteOrderTraits::load.
include/bytespool/FieldCodec.hpp:39-43 — decode() also asserts aMessage.size() >= TOffset + sizeof(TValue) then calls load() on aMessage.subspan(TOffset, sizeof(TValue)).
examples/ouch/src/OuchLayouts.hpp:50-76 — MessageFramer = LengthPrefixedFramer<Field<uint16_t,0>, MessageLengthFieldSize(2), MaxMessageSize(1024), PayloadOnly>.
examples/ouch/src/splitter/MessageSplitter.hpp:160-178 — feedDirect() passes remaining (can be 1 byte) to FrameScanner::scan(); on NeedMore it stores carry-over.
examples/ouch/src/splitter/FrameScanner.hpp:117-129 — scan() forwards directly to myFramer.frame(aAvailable).
examples/ouch/tests/src/OuchSplitterTest.cpp:254-265 — test feeds firstByte = 1-byte array (0x04) intentionally, then second byte 0x01 to form invalid length 0x0401 (>1024). This is a valid carry-over/validation scenario.
Is something wrong?

Runtime behavior: safe. The 1-byte buffer hits frame()'s aData.size() < HeaderSize guard (LengthPrefixedFramer.hpp:49-51) and returns needMore() before any 2-byte load. The test’s split feed is intentional.
Build warning: real/annoying in Release+fortify. GCC inlines the whole chain into the test; it sees the source object backing aData.data() is a 1-byte std::array (OuchSplitterTest.cpp:256) and sees memcpy of 2 bytes (Endian.hpp:49, via fortify wrapper). The span-size guard prevents execution, but the fortify/object-size diagnostic still flags the memcpy call site in this inlined context. Not a memory bug, but will fail clean builds with -Werror / strict warnings.
Fix options (no code changed; proposal only)

Harden ByteOrderTraits::load against the fortify pattern (preferred, local): avoid raw memcpy from the caller-provided span pointer when object size is opaque. Read bytes portably into the unsigned value (big-endian byte loop) or copy into a local std::array<std::byte,sizeof(TValue)> first via indexed reads, then memcpy/bit_cast from that fixed-size local. Keeps API/behavior same; removes memcpy-from-undersized-source-object shape. Also add an explicit defensive if (aData.size() < sizeof(TValue)) return TValue{}; (or keep assert + guard) so optimizer sees the bound.
Add a redundant size guard in load()/decode() visible to optimizer: if (aData.size() < sizeof(TValue)) std::unreachable()/return {}; before memcpy. Minimal, but unreachable() would be wrong if ever violated; a plain return is defensive but changes silent-failure contract (currently assert-only).
Restructure framer to pass a size-proven subspan: after the HeaderSize check, use aData.first(HeaderSize) / field-sized subspan sourced from a local copy — not enough alone because original pointer provenance remains.
Test-only workaround (not recommended): feed 2-byte buffer as one chunk. Breaks the test’s purpose (split length across feeds).
Suppress warning narrowly (last resort): #pragma GCC diagnostic around load() or compile flag. Hides real future bounds issues.
Recommend option 1: make load() do a bounded, byte-wise big-endian read (or memcpy from a local fixed-size buffer filled by bounded indexing). It eliminates the fortify trigger, keeps the precondition/assert, and preserves endianness semantics without touching call sites/tests. Also add a unit note

: no runtime behavior change for valid inputs.
*/

    splitter.feed(2, firstByte, [](bytespool::Bytes) {},
        [&](ouch::SplitterError aError) { errors.push_back(aError); });
    splitter.feed(2, invalidRemainder, [](bytespool::Bytes) {},
        [&](ouch::SplitterError aError) { errors.push_back(aError); });
    splitter.feed(9, otherStream, [&](bytespool::Bytes) { ++otherStreamMessages; },
        [&](ouch::SplitterError aError) { errors.push_back(aError); });

    EXPECT_EQ(errors, (std::vector<ouch::SplitterError>{ouch::SplitterError::FrameTooLarge}));
    EXPECT_EQ(otherStreamMessages, 1U);
    EXPECT_EQ(splitter.bufferedBytes(), 0U);
}

/// @test EnforcesTotalBufferedByteLimit
/// Scenario: a fragmented frame would push retained bytes past the configured
///           budget.
/// Arrange: splitter limits {2 bytes buffered, 4 streams}; feed a 3-byte
///          fragment of a frame declaring a 4-byte payload.
/// Act: one feed() on stream 4.
/// Assert: BufferLimitExceeded reported, bufferedBytes() 0, pendingStreams()
///         empty.
/// Behaviour: the retentive path is bounded — the splitter drops the partial
///            frame rather than buffering it.
/// Concern: fail-closed on the limit; retaining the over-budget fragment "to
///          see if it completes" is how a slow-drip peer exhausts memory.
TEST(OuchMessageSplitter, EnforcesTotalBufferedByteLimit) {
    Splitter splitter({2, 4});
    const std::array partial{byte(0), byte(4), byte(1)};
    std::vector<ouch::SplitterError> errors;

    splitter.feed(4, partial, [](bytespool::Bytes) {},
        [&](ouch::SplitterError aError) { errors.push_back(aError); });

    EXPECT_EQ(errors, (std::vector<ouch::SplitterError>{ouch::SplitterError::BufferLimitExceeded}));
    EXPECT_EQ(splitter.bufferedBytes(), 0U);
    EXPECT_TRUE(splitter.pendingStreams().empty());
}

/// @test EnforcesPendingStreamLimit
/// Scenario: a new stream starts a partial frame while the pending-stream
///           budget is already consumed.
/// Arrange: splitter limits {64 bytes buffered, 1 pending stream}; feed 1
///          partial byte on stream 1, then 1 partial byte on stream 2.
/// Act: two feed() calls on distinct streams.
/// Assert: one TooManyStreams error; pendingStreams() still shows exactly
///         {{1, 1}}; bufferedBytes() == 1.
/// Behaviour: the rejection is clean — the existing stream's state is untouched
///            and the new stream simply is not tracked.
/// Concern: per-stream maps are an unbounded allocation keyed by peer-supplied
///          stream id; without this cap a peer can grow the map at will.
TEST(OuchMessageSplitter, EnforcesPendingStreamLimit) {
    Splitter splitter({64, 1});
    const std::array partial{byte(0)};
    std::vector<ouch::SplitterError> errors;

    splitter.feed(1, partial, [](bytespool::Bytes) {},
        [&](ouch::SplitterError aError) { errors.push_back(aError); });
    splitter.feed(2, partial, [](bytespool::Bytes) {},
        [&](ouch::SplitterError aError) { errors.push_back(aError); });

    EXPECT_EQ(errors, (std::vector<ouch::SplitterError>{ouch::SplitterError::TooManyStreams}));
    EXPECT_EQ(splitter.pendingStreams(), (std::vector<ouch::PendingStream>{{1, 1}}));
    EXPECT_EQ(splitter.bufferedBytes(), 1U);
}



/// @test ProcessesFullMessagesAndRetainsTrailingFragmentAfterCarryOver
/// Scenario: a feed starts with the tail of a message carried over from the
///           previous feed, continues with a complete message, and ends with a
///           fragment of a third.
/// Arrange: feed the first 2 bytes of an 'A' message on stream 21; then build a
///          continuation of [rest of 'A'][complete 'S'][first 3 bytes of 'E'].
/// Act: feed the continuation, then the remaining bytes of the 'E' message.
/// Assert: 'A' and 'S' delivered during the continuation feed; the 'S' message
///         pointer equals continuation.data() + (first.size() - 2), i.e. it
///         was not copied; 3 bytes retained as the 'E' prefix; after the final
///         feed the 'E' message is delivered, no errors, nothing buffered.
/// Behaviour: carry-over prepending, zero-copy delivery and trailing-fragment
///            retention all coexist inside a single feed() call.
/// Concern: this is the mixed-mode case an optimisation pass is most likely to
///          break — either the prepended prefix leaks into the next message or
///          the contiguous middle message gets needlessly copied.
TEST(OuchMessageSplitter, ProcessesFullMessagesAndRetainsTrailingFragmentAfterCarryOver) {
    Splitter splitter(ouch::DefaultSplitterLimits);
    const auto first = makeMessage('A');
    const auto second = makeMessage('S');
    const auto third = makeMessage('E', 6);
    std::vector<std::byte> continuation;
    continuation.insert(continuation.end(), first.begin() + 2, first.end());
    append(continuation, second);
    const std::size_t thirdPrefix = 3;
    continuation.insert(continuation.end(), third.begin(), third.begin() +
                        static_cast<std::ptrdiff_t>(thirdPrefix));

    std::vector<std::vector<std::byte>> received;
    std::vector<const std::byte*> messageStarts;
    std::vector<ouch::SplitterError> errors;
    splitter.feed(21, bytespool::Bytes{first.data(), 2},
        [&](bytespool::Bytes aMessage) { received.emplace_back(aMessage.begin(), aMessage.end()); },
        [&](ouch::SplitterError aError) { errors.push_back(aError); });
    splitter.feed(21, continuation,
        [&](bytespool::Bytes aMessage) {
            received.emplace_back(aMessage.begin(), aMessage.end());
            messageStarts.push_back(aMessage.data());
        },
        [&](ouch::SplitterError aError) { errors.push_back(aError); });

    ASSERT_EQ(received.size(), 2U);
    EXPECT_EQ(received[0], first);
    EXPECT_EQ(received[1], second);
    EXPECT_EQ(messageStarts[1], continuation.data() + (first.size() - 2));
    EXPECT_EQ(splitter.bufferedBytes(), thirdPrefix);

    splitter.feed(21, bytespool::Bytes{third.data() + thirdPrefix, third.size() - thirdPrefix},
        [&](bytespool::Bytes aMessage) { received.emplace_back(aMessage.begin(), aMessage.end()); },
        [&](ouch::SplitterError aError) { errors.push_back(aError); });

    ASSERT_EQ(received.size(), 3U);
    EXPECT_EQ(received[2], third);
    EXPECT_TRUE(errors.empty());
    EXPECT_EQ(splitter.bufferedBytes(), 0U);
}

/// @test ClearsPartialStateWhenMessageCallbackThrows
/// Scenario: the consumer's message callback throws while completing a
///           reassembled frame.
/// Arrange: feed 1 byte of a message on stream 15 so 1 byte is retained.
/// Act: feed the remainder with a callback that throws std::runtime_error.
/// Assert: the exception propagates out of feed(); afterwards bufferedBytes()
///         is 0 and pendingStreams() is empty.
/// Behaviour: an exception from the consumer resets that stream's partial
///            state instead of leaving it half-consumed.
/// Concern: without the reset, a retry would prepend the same 1 byte and
///          deliver the message twice — a duplicate order on the wire.
TEST(OuchMessageSplitter, ClearsPartialStateWhenMessageCallbackThrows) {
    Splitter splitter(ouch::DefaultSplitterLimits);
    const auto message = makeMessage('A');
    const std::array firstByte{message[0]};

    splitter.feed(15, firstByte, [](bytespool::Bytes) {}, [](ouch::SplitterError) {});
    EXPECT_EQ(splitter.bufferedBytes(), 1U);

    EXPECT_THROW(splitter.feed(15,
        bytespool::Bytes{message.data() + 1, message.size() - 1},
        [](bytespool::Bytes) { throw std::runtime_error("consumer failed"); },
        [](ouch::SplitterError) {}), std::runtime_error);

    EXPECT_EQ(splitter.bufferedBytes(), 0U);
    EXPECT_TRUE(splitter.pendingStreams().empty());
}

/// @test SupportsResetStreamAndResetAll
/// Scenario: the caller drops one stream, then all of them.
/// Arrange: put 1 partial byte on streams 1 and 2.
/// Act: resetStream(1); inspect; resetAll(); inspect.
/// Assert: after resetStream(1) only {{2, 1}} remains; after resetAll() no
///         pending streams and 0 buffered bytes.
/// Behaviour: state can be discarded at stream granularity (one peer
///            disconnects) or wholesale (shutdown, session restart).
/// Concern: resetStream must not disturb unrelated streams; both resets must
///          leave the splitter reusable, since it outlives connections.
TEST(OuchMessageSplitter, SupportsResetStreamAndResetAll) {
    Splitter splitter(ouch::DefaultSplitterLimits);
    const std::array partial{byte(0)};

    splitter.feed(1, partial, [](bytespool::Bytes) {}, [](ouch::SplitterError) {});
    splitter.feed(2, partial, [](bytespool::Bytes) {}, [](ouch::SplitterError) {});
    splitter.resetStream(1);
    EXPECT_EQ(splitter.pendingStreams(), (std::vector<ouch::PendingStream>{{2, 1}}));

    splitter.resetAll();
    EXPECT_TRUE(splitter.pendingStreams().empty());
    EXPECT_EQ(splitter.bufferedBytes(), 0U);
}

}  // namespace
