#pragma once

#include <concepts>
#include <exception>
#include <expected>
#include <functional>
#include <type_traits>
#include <utility>

namespace bytespool::detail {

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
