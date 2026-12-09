#pragma once

#include "Types.hpp"

#include <concepts>
#include <cstddef>
#include <expected>

namespace bytespool {

enum class SourceErrorCode { OpenFailed, ReadFailed, InvalidReadSize };

struct SourceError {
    SourceErrorCode myCode{};
    int mySystemError{0};

    friend constexpr bool operator==(const SourceError&, const SourceError&) = default;
};

using ReadResult = std::expected<std::size_t, SourceError>;

template <typename TSource>
concept ByteSource = requires(TSource aSource, MutableBytes aOutput) {
    { aSource.read(aOutput) } noexcept -> std::same_as<ReadResult>;
};

}  // namespace bytespool
