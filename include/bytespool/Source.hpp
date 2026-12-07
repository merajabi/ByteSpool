#pragma once

#include "Types.hpp"

#include <concepts>
#include <cstddef>
#include <expected>

namespace bytespool {

enum class SourceErrorCode { OpenFailed, ReadFailed, InvalidReadSize };

struct SourceError {
    SourceErrorCode myCode;
    int mySystemError{0};
};

// A zero-byte result means clean EOF. Sources must not throw from read().
using ReadResult = std::expected<std::size_t, SourceError>;

template <typename TSource>
concept ByteSource = requires(TSource aSource, MutableBytes aOutput) {
    { aSource.read(aOutput) } -> std::same_as<ReadResult>;
};

}  // namespace bytespool
