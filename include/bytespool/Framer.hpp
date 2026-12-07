#pragma once

#include "Error.hpp"
#include "Field.hpp"
#include "MessageView.hpp"
#include "Types.hpp"

#include <concepts>
#include <cstddef>
#include <utility>

namespace bytespool {

struct FrameResult {
    enum class Kind { NeedMore, Complete, Error };

    Kind myKind;
    std::size_t myLength;  // valid only for Complete
    ErrorCode myError;     // valid only for Error

    [[nodiscard]] static constexpr FrameResult needMore() noexcept {
        return {Kind::NeedMore, 0, ErrorCode::FrameTooShort};
    }

    [[nodiscard]] static constexpr FrameResult complete(std::size_t aLength) noexcept {
        return {Kind::Complete, aLength, ErrorCode::FrameTooShort};
    }

    [[nodiscard]] static constexpr FrameResult failure(ErrorCode aCode) noexcept {
        return {Kind::Error, 0, aCode};
    }
};

// A framer determines the size of the next complete frame from available bytes.
template <typename TFramer>
concept FramerPolicy = requires(const TFramer aFramer, Bytes aData) {
    { aFramer.frame(aData) } -> std::same_as<FrameResult>;
    { TFramer::MaxFrameSize } -> std::convertible_to<std::size_t>;
};

enum class LengthMeaning { PayloadOnly, WholeFrame };

template <typename TField>
concept UnsignedField =
    FieldDescriptor<TField> && FixedWidthUnsigned<typename TField::ValueType>;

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
    static_assert(TMeaning == LengthMeaning::PayloadOnly ||
                      TMeaning == LengthMeaning::WholeFrame,
                  "unsupported length meaning");

public:
    static constexpr std::size_t HeaderSize = THeaderSize;
    static constexpr std::size_t MaxFrameSize = TMaxFrameSize;

    [[nodiscard]] FrameResult frame(Bytes aData) const noexcept {
        // Do not inspect any header field until the complete fixed header exists.
        if (aData.size() < HeaderSize) {
            return FrameResult::needMore();
        }

        using LengthLayout = Layout<TLengthField>;
        const auto header = MessageView<LengthLayout>::create(aData);
        if (!header) {
            // This should be unreachable after the HeaderSize check, but keeps
            // the field-access precondition explicit and robust to future changes.
            return FrameResult::needMore();
        }

        const auto declaredLength = header->template get<TLengthField>();
        std::size_t frameSize = 0;

        if constexpr (TMeaning == LengthMeaning::PayloadOnly) {
            const std::size_t maxPayloadSize = MaxFrameSize - HeaderSize;
            if (std::cmp_greater(declaredLength, maxPayloadSize)) {
                return FrameResult::failure(ErrorCode::FrameTooLarge);
            }

            // The comparison above proves this conversion and addition safe.
            frameSize = HeaderSize + static_cast<std::size_t>(declaredLength);
        } else {
            if (std::cmp_less(declaredLength, HeaderSize)) {
                return FrameResult::failure(ErrorCode::FrameTooShort);
            }
            if (std::cmp_greater(declaredLength, MaxFrameSize)) {
                return FrameResult::failure(ErrorCode::FrameTooLarge);
            }

            // The comparisons above prove the declared size fits size_t and
            // the configured maximum before conversion.
            frameSize = static_cast<std::size_t>(declaredLength);
        }

        if (aData.size() < frameSize) {
            return FrameResult::needMore();
        }

        return FrameResult::complete(frameSize);
    }
};

}  // namespace bytespool
