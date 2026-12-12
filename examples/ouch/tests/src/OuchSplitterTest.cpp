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

std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

std::vector<std::byte> makeMessage(char aType, std::size_t aBodySize = 0) {
    const std::size_t payloadSize = 2 + aBodySize; // packet type + message type + body
    std::vector<std::byte> message(payloadSize + 2, byte(0));
    message[0] = byte(static_cast<unsigned int>((payloadSize >> 8U) & 0xFFU));
    message[1] = byte(static_cast<unsigned int>(payloadSize & 0xFFU));
    message[2] = byte(1); // packet type
    message[3] = byte(static_cast<unsigned char>(aType));
    return message;
}

void append(std::vector<std::byte>& aTarget, const std::vector<std::byte>& aSource) {
    aTarget.insert(aTarget.end(), aSource.begin(), aSource.end());
}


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

TEST(OuchMessageSplitter, InvalidLengthDiscardsOnlyAffectedStream) {
    Splitter splitter(ouch::DefaultSplitterLimits);
    const std::array firstByte{byte(0x04)};
    const std::array invalidRemainder{byte(0x01)}; // length 1025 > configured maximum
    const auto otherStream = makeMessage('S');
    std::vector<ouch::SplitterError> errors;
    std::size_t otherStreamMessages = 0;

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
