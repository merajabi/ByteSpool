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

enum class RegistrationError {
    DuplicateHandler,
    EmptyHandler,
    RegistrationClosed
};

using DispatchResult = std::expected<void, ErrorCode>;

// Routes messages by a one-byte field. Register handlers before the first
// dispatch; dispatching closes registration so the lookup table stays stable.
// The context is supplied by the caller and is not owned by the dispatcher.
template <FieldDescriptor TTypeField, typename TContext>
class Dispatcher {
    static_assert(std::is_same_v<typename TTypeField::ValueType, std::uint8_t>,
                  "Dispatcher's type field must be Field<std::uint8_t, ...>");

public:
    using Context = TContext;
    using Handler = std::function<void(const Context&, Bytes)>;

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
    std::array<Handler, 256> myHandlers{};
    bool myRegistrationClosed{false};
};

}  // namespace bytespool
