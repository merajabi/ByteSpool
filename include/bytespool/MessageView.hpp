#pragma once

#include "Error.hpp"
#include "Field.hpp"
#include "FieldCodec.hpp"
#include "Types.hpp"

#include <cassert>
#include <expected>

namespace bytespool {

// A non-owning, validated view over a message with a known compile-time layout.
// The underlying bytes must outlive the view and must not be mutated while used.
template <typename TLayout>
class MessageView {
public:
    [[nodiscard]] static std::expected<MessageView, ErrorCode> create(Bytes aData) noexcept {
        if (aData.size() < TLayout::MinSize) {
            return std::unexpected(ErrorCode::MessageTooShort);
        }
        return MessageView{aData};
    }

    [[nodiscard]] Bytes bytes() const noexcept { return myData; }

    template <typename TField>
        requires FieldOf<TField, TLayout>
    [[nodiscard]] typename TField::ValueType get() const noexcept {
        assert(myData.size() >= TLayout::MinSize);
        assert(TField::End <= myData.size());
        return detail::FieldCodec<TField>::decode(myData);
    }

private:
    explicit MessageView(Bytes aData) noexcept : myData(aData) {}

    Bytes myData;
};

}  // namespace bytespool
