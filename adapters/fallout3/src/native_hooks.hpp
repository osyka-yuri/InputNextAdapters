#pragma once

#include <utility>

namespace fallout3_adapter {
struct HookStatus {
    bool main_loop{};
    bool dry_fire{};
    bool attack{};
    bool hit{};
    bool misc_stat{};
    bool equip{};
    bool lockpick_break{};
    bool terminal_failure{};
    bool repair{};
    bool keyboard_mouse_bypass{};
    bool mouse_aim{};

    [[nodiscard]] bool complete() const noexcept {
        return main_loop && dry_fire && attack && hit && misc_stat && equip && lockpick_break &&
               terminal_failure && repair;
    }

    [[nodiscard]] bool all_requested(bool bypass_requested) const noexcept {
        return complete() && (!bypass_requested || (keyboard_mouse_bypass && mouse_aim));
    }
};

namespace detail {
template <typename MainLoopInstall, typename RemainingInstall>
[[nodiscard]] HookStatus install_hook_groups(MainLoopInstall&& install_main_loop,
    RemainingInstall&& install_remaining) {
    HookStatus status{};
    status.main_loop = std::forward<MainLoopInstall>(install_main_loop)();
    if (status.main_loop) {
        std::forward<RemainingInstall>(install_remaining)(status);
    }
    return status;
}
} // namespace detail

[[nodiscard]] HookStatus install_native_hooks(
    bool allow_keyboard_mouse_with_gamepad = false) noexcept;
} // namespace fallout3_adapter
