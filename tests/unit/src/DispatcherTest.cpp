#include <bytespool/Dispatcher.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include <gtest/gtest.h>

namespace {

std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

using TypeField = bytespool::Field<std::uint8_t, 2>;
using TestDispatcher = bytespool::Dispatcher<TypeField, std::uint16_t>;

}  // namespace

TEST(Dispatcher, RoutesMessageAndPassesCallerContext) {
    TestDispatcher dispatcher;
    std::uint16_t observedContext = 0;
    std::uint8_t observedType = 0;
    std::size_t observedSize = 0;

    const auto registration = dispatcher.on(
        0x41, [&](const std::uint16_t& aContext, bytespool::Bytes aMessage) {
            observedContext = aContext;
            observedType = static_cast<std::uint8_t>(aMessage[2]);
            observedSize = aMessage.size();
        });
    ASSERT_TRUE(registration.has_value());

    const std::array message{byte(0x10), byte(0x20), byte(0x41), byte(0x30)};
    const auto result = dispatcher.dispatch(77, message);

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(observedContext, 77);
    EXPECT_EQ(observedType, 0x41);
    EXPECT_EQ(observedSize, message.size());
}

TEST(Dispatcher, RejectsDuplicateRegistrationWithoutReplacingHandler) {
    TestDispatcher dispatcher;
    int calls = 0;
    ASSERT_TRUE(dispatcher.on(0x01, [&](const auto&, auto) { calls = 1; }));

    const auto duplicate = dispatcher.on(0x01, [&](const auto&, auto) { calls = 2; });
    ASSERT_FALSE(duplicate.has_value());
    EXPECT_EQ(duplicate.error(), bytespool::RegistrationError::DuplicateHandler);

    const std::array message{byte(0x00), byte(0x00), byte(0x01)};
    ASSERT_TRUE(dispatcher.dispatch(0, message));
    EXPECT_EQ(calls, 1);
}

TEST(Dispatcher, RejectsEmptyHandler) {
    TestDispatcher dispatcher;
    const auto result = dispatcher.on(0x01, TestDispatcher::Handler{});

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), bytespool::RegistrationError::EmptyHandler);
}

TEST(Dispatcher, ReportsMessageShorterThanTypeField) {
    TestDispatcher dispatcher;
    const std::array message{byte(0x10), byte(0x20)};

    const auto result = dispatcher.dispatch(0, message);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), bytespool::ErrorCode::MessageTooShort);
}

TEST(Dispatcher, ReportsUnknownType) {
    TestDispatcher dispatcher;
    const std::array message{byte(0x10), byte(0x20), byte(0xFE)};

    const auto result = dispatcher.dispatch(0, message);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), bytespool::ErrorCode::UnknownType);
}

TEST(Dispatcher, ConvertsHandlerExceptionToHandlerFailed) {
    TestDispatcher dispatcher;
    ASSERT_TRUE(dispatcher.on(0x22, [](const auto&, auto) {
        throw std::runtime_error("handler failure");
    }));
    const std::array message{byte(0x00), byte(0x00), byte(0x22)};

    const auto result = dispatcher.dispatch(0, message);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), bytespool::ErrorCode::HandlerFailed);
}

TEST(Dispatcher, ClosesRegistrationOnFirstDispatch) {
    TestDispatcher dispatcher;
    const std::array message{byte(0x00), byte(0x00), byte(0xFF)};

    EXPECT_FALSE(dispatcher.dispatch(0, message));
    const auto registration = dispatcher.on(0x01, [](const auto&, auto) {});

    ASSERT_FALSE(registration.has_value());
    EXPECT_EQ(registration.error(), bytespool::RegistrationError::RegistrationClosed);
}

TEST(Dispatcher, HandlesHighestTypeCode) {
    TestDispatcher dispatcher;
    bool called = false;
    ASSERT_TRUE(dispatcher.on(0xFF, [&](const auto&, auto) { called = true; }));
    const std::array message{byte(0x00), byte(0x00), byte(0xFF)};

    ASSERT_TRUE(dispatcher.dispatch(0, message));
    EXPECT_TRUE(called);
}
