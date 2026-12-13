/**
 * @file Dispatcher.hpp
 * @brief Compile-time message dispatcher routing on a one-byte type field.
 */

#pragma once

#include "Error.hpp"
#include "Field.hpp"
#include "MessageView.hpp"
#include "Types.hpp"

#include <array>
#include <cstdint>
#include <expected>
#include <functional>
#include <type_traits>
#include <utility>

namespace bytespool {

/**
 * @brief Reasons a handler registration via Dispatcher::on() can fail.
 */
enum class RegistrationError {
    DuplicateHandler,   ///< A handler is already registered for the requested type.
    EmptyHandler,       ///< The supplied handler is empty (null std::function).
    RegistrationClosed  ///< Registration is closed; no further handlers are accepted.
};

/**
 * @brief Result of a Dispatcher::dispatch() call: void on success, ErrorCode on failure.
 */
using DispatchResult = std::expected<void, ErrorCode>;

/**
 * @brief Routes messages to handlers selected by a one-byte type field.
 * @details Handlers must be registered with on() before the first dispatch()
 *          call. The first dispatch() closes registration, so the 256-slot
 *          lookup table stays stable and dispatch never races registration.
 *          The context is supplied by the caller on each dispatch and is not
 *          owned by the dispatcher.
 * @tparam TTypeField Field descriptor locating the type byte in the message.
 *         Its ValueType must be std::uint8_t (enforced by the static_assert
 *         below) so the decoded type can index the 256-slot handler table.
 * @tparam TContext Caller-supplied context type forwarded to handlers.
 */
template <FieldDescriptor TTypeField, typename TContext>
class Dispatcher {
    // The type field must decode to std::uint8_t so the value can index the
    // 256-entry table (one slot per possible byte value) without bounds mapping.
    static_assert(std::is_same_v<typename TTypeField::ValueType, std::uint8_t>,
                  "Dispatcher's type field must be Field<std::uint8_t, ...>");

public:
    /** @brief Caller-supplied context type forwarded to handlers on dispatch. */
    using Context = TContext;
    /** @brief Handler invoked with the caller context and the full message bytes. */
    using Handler = std::function<void(const Context&, Bytes)>;

    /**
     * @brief Registers a handler for a message type.
     * @details An existing slot is never replaced: registering a second handler
     *          for an occupied type fails with RegistrationError::DuplicateHandler.
     * @param[in] aType Message type byte selecting the handler slot (0-255).
     * @param[in] aHandler Handler to invoke for messages of type aType.
     * @return Empty expected on success; std::unexpected carrying
     *         RegistrationError::RegistrationClosed if registration was already
     *         closed by a prior dispatch(), RegistrationError::EmptyHandler if
     *         aHandler is empty, or RegistrationError::DuplicateHandler if the
     *         slot for aType is already occupied.
     * @post On success, the slot myHandlers[aType] holds aHandler.
     */
    [[nodiscard]] std::expected<void, RegistrationError> on(std::uint8_t aType, Handler aHandler) {
        if (myRegistrationClosed) {
            return std::unexpected(RegistrationError::RegistrationClosed);
        }
        if (!aHandler) {
            return std::unexpected(RegistrationError::EmptyHandler);
        }

        Handler& slot = myHandlers[aType];
        if (slot) {
            return std::unexpected(RegistrationError::DuplicateHandler);
        }

        slot = std::move(aHandler);
        return {};
    }

    /**
     * @brief Dispatches a message to the handler registered for its type byte.
     * @details Closes registration as a side effect (myRegistrationClosed is set
     *          first), so any later on() call fails with
     *          RegistrationError::RegistrationClosed. Handler exceptions never
     *          escape: the try/catch around the handler call converts any thrown
     *          exception into ErrorCode::HandlerFailed.
     * @param[in] aContext Caller-supplied context forwarded to the handler; not owned.
     * @param[in] aMessage Raw message bytes; must be large enough for the type layout.
     * @return Empty expected on success; std::unexpected carrying
     *         ErrorCode::MessageTooShort if the message is smaller than the layout
     *         minimum, ErrorCode::UnknownType if no handler is registered for the
     *         decoded type byte, or ErrorCode::HandlerFailed if the handler threw.
     */
    [[nodiscard]] DispatchResult dispatch(const Context& aContext, Bytes aMessage) {
        myRegistrationClosed = true;

        using TypeLayout = Layout<TTypeField>;
        const auto view = MessageView<TypeLayout>::create(aMessage);
        if (!view) {
            return std::unexpected(ErrorCode::MessageTooShort);
        }

        const std::uint8_t type = view->template get<TTypeField>();
        const Handler& handler = myHandlers[type];
        if (!handler) {
            return std::unexpected(ErrorCode::UnknownType);
        }

        try {
            handler(aContext, aMessage);
        } catch (...) {
            return std::unexpected(ErrorCode::HandlerFailed);
        }

        return {};
    }

private:
    std::array<Handler, 256> myHandlers{};  ///< Fixed 256-slot handler table indexed by type byte (one slot per std::uint8_t value).
    bool myRegistrationClosed{false};       ///< True once dispatch() has run; blocks further on() registrations.
};

}  // namespace bytespool
