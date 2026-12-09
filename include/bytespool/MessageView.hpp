/**
 * @file MessageView.hpp
 * @brief Type-safe non-owning message view over byte layouts.
 */

#pragma once

#include "Error.hpp"
#include "Field.hpp"
#include "FieldCodec.hpp"
#include "Types.hpp"

#include <cassert>
#include <expected>

namespace bytespool {

/**
 * @brief A non-owning, validated view over a message with a known compile-time layout.
 * @details The underlying bytes must outlive the view and must not be mutated while used.
 * @tparam TLayout Layout descriptor specifying accessible fields.
 */
template <typename TLayout>
class MessageView {
public:
    /**
     * @brief Factory method creating a MessageView after validating minimum size constraints.
     * @param[in] aData Raw underlying byte buffer.
     * @return Expected containing the initialized MessageView on success, or ErrorCode::MessageTooShort.
     */
    [[nodiscard]] static std::expected<MessageView, ErrorCode> create(Bytes aData) noexcept {
        if (aData.size() < TLayout::MinSize) {
            return std::unexpected(ErrorCode::MessageTooShort);
        }
        return MessageView{aData};
    }

    /**
     * @brief Returns the underlying raw byte span of the message.
     * @return Immutable bytes span.
     */
    [[nodiscard]] Bytes bytes() const noexcept { return myData; }

    /**
     * @brief Accesses a specific field value within the layout.
     * @tparam TField Field descriptor; must satisfy FieldOf<TField, TLayout>.
     * @return Decoded value of the field.
     * @pre Message size satisfies layout requirements and field bounds.
     */
    template <typename TField>
        requires FieldOf<TField, TLayout>
    [[nodiscard]] typename TField::ValueType get() const noexcept {
        assert(myData.size() >= TLayout::MinSize);
        assert(TField::End <= myData.size());
        return detail::FieldCodec<TField>::decode(myData);
    }

private:
    /**
     * @brief Private constructor.
     * @param[in] aData Validated underlying bytes.
     */
    explicit MessageView(Bytes aData) noexcept : myData(aData) {}

    Bytes myData;  ///< Non-owning view of message bytes.
};

}  // namespace bytespool
