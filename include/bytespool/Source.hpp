/**
 * @file Source.hpp
 * @brief Byte source interfaces and error model.
 */

#pragma once

#include "Types.hpp"

#include <concepts>
#include <cstddef>
#include <expected>

namespace bytespool {

/**
 * @brief Enumeration of source-related error conditions.
 */
enum class SourceErrorCode { 
    OpenFailed,      ///< Failed to open the source (e.g., file not found).
    ReadFailed,      ///< Read operation reported a system I/O error.
    InvalidReadSize  ///< Requested read size is invalid (e.g., zero).
};

/**
 * @brief Encapsulates an I/O source error, including system-level context.
 */
struct SourceError {
    SourceErrorCode myCode{}; ///< Source error category.
    int mySystemError{0};     ///< System error code (e.g., errno).

    /// Default equality comparison.
    friend constexpr bool operator==(const SourceError&, const SourceError&) = default;
};

/// Result type for byte source read operations.
using ReadResult = std::expected<std::size_t, SourceError>;

/**
 * @brief Concept defining the required interface for all byte input sources.
 * @tparam TSource Source implementation type.
 */
template <typename TSource>
concept ByteSource = requires(TSource aSource, MutableBytes aOutput) {
    /**
     * @brief Reads bytes from the source into the provided output buffer.
     * @param[in,out] aOutput Target buffer span.
     * @return Number of bytes read (0 on EOF), or SourceError on failure.
     */
    { aSource.read(aOutput) } noexcept -> std::same_as<ReadResult>;
};

}  // namespace bytespool
