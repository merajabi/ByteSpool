/**
 * @file GuardedInvoke.hpp
 * @brief Helper to invoke a callable and capture any thrown exceptions.
 */

#pragma once

#include <concepts>
#include <exception>
#include <expected>
#include <functional>
#include <type_traits>
#include <utility>

namespace bytespool::detail {

/**
 * @brief Invokes a callable and returns an expected containing the result or an exception_ptr.
 *
 * @details The call is wrapped in try/catch(...), so the function is noexcept:
 *          any exception escaping the callable is captured as an exception_ptr
 *          rather than propagating. Used by FrameProcessor so a throwing user
 *          callback cannot unwind through the reader loop.
 *
 * @tparam TCallback Callable type.
 * @tparam TArgs Argument types.
 * @param[in] aCallback The function to invoke.
 * @param[in] aArgs Arguments for the call; forwarded to the callable.
 * @return The callable's result, or the captured exception.
 * @note Never throws: exceptions are converted to std::unexpected.
 */
template <typename TCallback, typename... TArgs>
    requires std::invocable<TCallback&, TArgs...>
[[nodiscard]] auto invokeGuarded(TCallback& aCallback, TArgs&&... aArgs) noexcept
    -> std::expected<
        std::remove_cvref_t<std::invoke_result_t<TCallback&, TArgs...>>,
        std::exception_ptr> {
    using Result = std::remove_cvref_t<std::invoke_result_t<TCallback&, TArgs...>>;
    try {
        return Result{std::invoke(aCallback, std::forward<TArgs>(aArgs)...)};
    } catch (...) {
        return std::unexpected(std::current_exception());
    }
}

}  // namespace bytespool::detail
