/**
 * @file SplitterCallbacks.hpp
 * @brief Concepts describing the two callbacks MessageSplitter::feed() accepts.
 */

#pragma once

#include "SplitterError.hpp"

#include <bytespool/Types.hpp>

#include <concepts>

namespace ouch {

/**
 * @brief Concept for a complete-message callback.
 * @tparam TCallback Callable invocable with a read-only bytespool::Bytes span.
 *
 * The span is a view into caller-supplied payload or carry-over storage; it must
 * not be retained beyond the callback invocation, and the callback must not call
 * back into the same splitter.
 */
template <typename TCallback>
concept MessageCallback = std::invocable<TCallback&, bytespool::Bytes>;

/**
 * @brief Concept for a splitter-error callback.
 * @tparam TCallback Callable invocable with a SplitterError value.
 */
template <typename TCallback>
concept SplitterErrorCallback = std::invocable<TCallback&, SplitterError>;

}  // namespace ouch

