/**
 * @file DispatcherTest.cpp
 * @brief Unit tests for bytespool::Dispatcher: message routing, registration
 *        invariants, and dispatch error mapping.
 */

#include <bytespool/Dispatcher.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

#include <gtest/gtest.h>

namespace {

/**
 * @brief Helper casting an unsigned integer to std::byte for message literals.
 * @param aValue Integer value to cast.
 * @return Equivalent std::byte.
 */
std::byte byte(unsigned int aValue) {
    return static_cast<std::byte>(aValue);
}

/**
 * @brief Type-field alias under test: one-byte type field at message offset 2.
 */
using TypeField = bytespool::Field<std::uint8_t, 2>;

/**
 * @brief Dispatcher alias under test: one-byte type field, uint16_t caller context.
 */
using TestDispatcher = bytespool::Dispatcher<TypeField, std::uint16_t>;

}  // namespace

/**
 * @test
 * @scenario Registered handler receives the message and the caller context.
 * @arrange Register handler for type 0x41 capturing context, type byte, and size;
 *          build 4-byte message with type byte at Field offset 2.
 * @act dispatch(77, message).
 * @assert Dispatch succeeds; handler observed context 77, type 0x41, and the full
 *         message size.
 * @why Core routing contract: the type is extracted at the configured field offset
 *       and the caller-owned context is forwarded unmodified to the handler.
 */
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

/**
 * @test
 * @scenario Duplicate registration for the same type is rejected; original handler kept.
 * @arrange Register handler for type 0x01 setting calls=1; attempt a second handler
 *          for 0x01 setting calls=2.
 * @act Check the duplicate result, then dispatch a type-0x01 message.
 * @assert Duplicate on() fails with RegistrationError::DuplicateHandler; dispatch
 *         still invokes the first handler (calls == 1).
 * @why Registration invariant: the first handler wins; an existing slot is never
 *       silently replaced.
 */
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

/**
 * @test
 * @scenario Empty (default-constructed) handler is refused.
 * @arrange Default-construct a TestDispatcher::Handler.
 * @act on(0x01, TestDispatcher::Handler{}).
 * @assert Registration fails with RegistrationError::EmptyHandler.
 * @why Registration invariant: an empty std::function must not occupy a slot,
 *       otherwise a later dispatch would report UnknownType instead of surfacing
 *       the registration mistake.
 */
TEST(Dispatcher, RejectsEmptyHandler) {
    TestDispatcher dispatcher;
    const auto result = dispatcher.on(0x01, TestDispatcher::Handler{});

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), bytespool::RegistrationError::EmptyHandler);
}

/**
 * @test
 * @scenario Message shorter than the type field is rejected.
 * @arrange 2-byte message; TypeField occupies byte offset 2 (field end = 3).
 * @act dispatch(0, message).
 * @assert Dispatch fails with ErrorCode::MessageTooShort.
 * @why Bounds safety: dispatch must not read the type field past the end of the
 *       message buffer.
 */
TEST(Dispatcher, ReportsMessageShorterThanTypeField) {
    TestDispatcher dispatcher;
    const std::array message{byte(0x10), byte(0x20)};

    const auto result = dispatcher.dispatch(0, message);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), bytespool::ErrorCode::MessageTooShort);
}

/**
 * @test
 * @scenario Well-formed message carrying an unregistered type is rejected.
 * @arrange 3-byte message with type 0xFE; no handlers registered.
 * @act dispatch(0, message).
 * @assert Dispatch fails with ErrorCode::UnknownType.
 * @why Error mapping: an unrouted type is a dispatch-time error, distinct from
 *       malformed-message and handler-failure errors.
 */
TEST(Dispatcher, ReportsUnknownType) {
    TestDispatcher dispatcher;
    const std::array message{byte(0x10), byte(0x20), byte(0xFE)};

    const auto result = dispatcher.dispatch(0, message);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), bytespool::ErrorCode::UnknownType);
}

/**
 * @test
 * @scenario Exception thrown inside a handler is converted to an error code.
 * @arrange Register handler for type 0x22 that throws std::runtime_error;
 *          3-byte message with type 0x22.
 * @act dispatch(0, message).
 * @assert Dispatch fails with ErrorCode::HandlerFailed.
 * @why Error mapping: dispatch must not let handler exceptions escape; callers
 *       observe a uniform std::expected error instead.
 */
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

/**
 * @test
 * @scenario First dispatch closes registration, even when that dispatch fails.
 * @arrange No handlers registered; 3-byte message with type 0xFF (unknown).
 * @act dispatch(0, message), then attempt on(0x01, ...).
 * @assert First dispatch fails (EXPECT_FALSE, unknown type); the subsequent on()
 *         fails with RegistrationError::RegistrationClosed.
 * @why Registration invariant: the lookup table is frozen by the first dispatch
 *       regardless of its outcome, keeping handler routing stable afterwards.
 */
TEST(Dispatcher, ClosesRegistrationOnFirstDispatch) {
    TestDispatcher dispatcher;
    const std::array message{byte(0x00), byte(0x00), byte(0xFF)};

    EXPECT_FALSE(dispatcher.dispatch(0, message));
    const auto registration = dispatcher.on(0x01, [](const auto&, auto) {});

    ASSERT_FALSE(registration.has_value());
    EXPECT_EQ(registration.error(), bytespool::RegistrationError::RegistrationClosed);
}

/**
 * @test
 * @scenario Top of the type range (0xFF) routes like any other type.
 * @arrange Register handler for type 0xFF; 3-byte message with type 0xFF.
 * @act dispatch(0, message).
 * @assert Dispatch succeeds; handler flag set to true.
 * @why Bounds: the full 0x00-0xFF range of the 256-slot handler table is usable,
 *       no off-by-one at the upper end.
 */
TEST(Dispatcher, HandlesHighestTypeCode) {
    TestDispatcher dispatcher;
    bool called = false;
    ASSERT_TRUE(dispatcher.on(0xFF, [&](const auto&, auto) { called = true; }));
    const std::array message{byte(0x00), byte(0x00), byte(0xFF)};

    ASSERT_TRUE(dispatcher.dispatch(0, message));
    EXPECT_TRUE(called);
}
