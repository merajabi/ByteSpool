#pragma once

#include "Endian.hpp"
#include "Error.hpp"
#include "Field.hpp"
#include "Types.hpp"

#include <cassert>
#include <expected>
#include <string_view>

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

    // The field must be part of TLayout. Bounds are guaranteed by create().
    template <typename TField>
        requires FieldOf<TField, TLayout>
    [[nodiscard]] typename TField::ValueType get() const noexcept {
        assert(myData.size() >= TLayout::MinSize);
        assert(TField::End <= myData.size());

        const Bytes fieldBytes = myData.subspan(TField::Offset, TField::Size);

        if constexpr (FixedWidthInteger<typename TField::ValueType>) {
            return detail::loadBigEndian<typename TField::ValueType>(fieldBytes);
        } else {
            static_assert(std::same_as<typename TField::ValueType, std::string_view>,
                          "unsupported field value type");
            static_assert(requires { TField::Pad; },
                          "text fields must declare their padding character");

            const std::string_view value{
                reinterpret_cast<const char*>(fieldBytes.data()), fieldBytes.size()};
            const std::size_t lastNonPadding = value.find_last_not_of(TField::Pad);

            if (lastNonPadding == std::string_view::npos) {
                return value.substr(0, 0);
            }

            return value.substr(0, lastNonPadding + 1);
        }
    }

private:
    explicit MessageView(Bytes aData) noexcept : myData(aData) {}

    Bytes myData;
};

}  // namespace bytespool
