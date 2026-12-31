#pragma once

#include "diagnostics.hpp"
#include "native_hook_sites.hpp"

#include <fallout_gamebryo/native_hook_patching.hpp>

#include <Windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace fallout3_adapter::detail {
using fallout_gamebryo::hook_address;
using fallout_gamebryo::verify_bytes;

[[nodiscard]] inline bool pin_self() noexcept {
    static bool pinned{};
    if (!pinned) {
        pinned = fallout_gamebryo::pin_module(fallout_gamebryo::hook_address(&pin_self));
    }
    return pinned;
}

template <std::size_t N>
[[nodiscard]] inline bool install_group(const HMODULE module,
    const char* name,
    const std::array<CallSite, N>& sites,
    std::uintptr_t replacement) noexcept {
    std::array<fallout_gamebryo::CallPatch, N> patches{};
    for (std::size_t i = 0U; i < N; ++i) {
        patches[i] = {.site = sites[i], .replacement = replacement};
    }
    const auto result = fallout_gamebryo::install_group(module, patches);
    if (result != fallout_gamebryo::HookInstallStatus::installed) {
        log(std::string_view{name});
    }
    return result == fallout_gamebryo::HookInstallStatus::installed;
}
} // namespace fallout3_adapter::detail
