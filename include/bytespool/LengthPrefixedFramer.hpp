#pragma once

#include "Field.hpp"
#include "FramerPolicy.hpp"
#include "MessageView.hpp"

#include <cassert>
#include <cstddef>
#include <utility>

namespace bytespool {

enum class LengthMeaning { PayloadOnly, WholeFrame };

// Frame = [fixed header][payload]. The length field is contained in the header.
// LengthMeaning is intentionally explicit at every instantiation.
template <UnsignedField TLengthField, std::size_t THeaderSize,
          std::size_t TMaxFrameSize, LengthMeaning TMeaning>
class LengthPrefixedFramer {
    static_assert(THeaderSize > 0, "header size must be greater than zero");
    static_assert(TLengthField::End <= THeaderSize,
                  "length field must fit inside the fixed header");
    static_assert(THeaderSize <= TMaxFrameSize,
                  "maximum frame size must hold at least the header");

public:
    static constexpr std::size_t HeaderSize = THeaderSize;
    static constexpr std::size_t MaxFrameSize = TMaxFrameSize;

    [[nodiscard]] FrameResult frame(Bytes aData) const noexcept {
        if (aData.size() < HeaderSize) {
            return FrameResult::needMore();
        }

        using LengthLayout = Layout<TLengthField>;
        const auto header = MessageView<LengthLayout>::create(aData);
        assert(header.has_value());
        if (!header) {
            return FrameResult::failure(ErrorCode::FrameTooShort);
        }

        const auto declaredLength = header->template get<TLengthField>();
        std::size_t frameSize = 0;

        if constexpr (TMeaning == LengthMeaning::PayloadOnly) {
            const std::size_t maximumPayloadSize = MaxFrameSize - HeaderSize;
            if (std::cmp_greater(declaredLength, maximumPayloadSize)) {
                return FrameResult::failure(ErrorCode::FrameTooLarge);
            }
            frameSize = HeaderSize + static_cast<std::size_t>(declaredLength);
        } else {
            if (std::cmp_less(declaredLength, HeaderSize)) {
                return FrameResult::failure(ErrorCode::FrameTooShort);
            }
            if (std::cmp_greater(declaredLength, MaxFrameSize)) {
                return FrameResult::failure(ErrorCode::FrameTooLarge);
            }
            frameSize = static_cast<std::size_t>(declaredLength);
        }

        if (aData.size() < frameSize) {
            return FrameResult::needMore();
        }

        return FrameResult::complete(frameSize);
    }
};

}  // namespace bytespool
