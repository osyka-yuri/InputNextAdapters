#pragma once

#include "diagnostics.hpp"
#include "native_hook_patching.hpp"
#include "native_hook_signatures.hpp"
#include "native_hook_sites.hpp"
#include "runtime_layout.hpp"

#include <fallout_gamebryo/native_input.hpp>

#include <Windows.h>

#include <bit>
#include <cstdint>

namespace fallout3_adapter::detail {
using UpdateInputFn = void(__thiscall*)(void*);
using SetDisable360Fn = void(__stdcall*)(bool);

[[nodiscard]] inline fallout_gamebryo::InputRoute sync_active_input_device(const void* input,
    bool mouse_aim_installed,
    fallout_gamebryo::InputRoute previous,
    const auto& gyro_active) noexcept {
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    const auto* const manager =
        *std::bit_cast<InterfaceManager* const*>(addresses::interface_manager);
    if (!manager || !manager->menu_root_tile || !manager->unk_0A0) {
        return {};
    }
    constexpr fallout_gamebryo::InputAddresses bindings{
        .globals = addresses::input_globals,
        .connected = addresses::xinput_connected,
        .disabled = addresses::disable_360_controller,
        .using_gamepad = addresses::using_gamepad,
        .current_pad = addresses::xinput_current_state,
        .previous_pad = addresses::xinput_previous_state,
    };
    return fallout_gamebryo::sync_input(input,
        bindings,
        mouse_aim_installed,
        previous,
        gyro_active,
        [](bool disabled) noexcept {
            std::bit_cast<SetDisable360Fn>(addresses::set_disable_360_controller)(disabled);
            return true;
        });
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
[[nodiscard]] inline bool install_keyboard_mouse_bypass(const HMODULE module,
    const std::uintptr_t replacement) noexcept {
    const bool helpers_verified =
        verify_bytes(module, addresses::set_disable_360_controller, sig_set_disable_360) &&
        verify_bytes(module, 0x00621760U, sig_update_ui_gamepad) &&
        verify_bytes(module, 0x006814B0U, sig_update_hud_gamepad) &&
        verify_bytes(module, addresses::update_input, sig_update_input_prologue);
    if (!helpers_verified) {
        log("keyboard/mouse-with-gamepad bypass skipped: input mode signature mismatch");
        return false;
    }
    if (!install_group(module,
            "keyboard/mouse-with-gamepad bypass skipped: OSInputGlobals::Update mismatch",
            update_input_sites,
            replacement)) {
        return false;
    }
    log("automatic keyboard/mouse and gamepad switching active");
    return true;
}

[[nodiscard]] inline bool install_mouse_aim(const HMODULE module,
    const std::uintptr_t replacement) noexcept {
    if (!verify_bytes(module, mouse_look_branch, sig_mouse_look)) {
        log("mouse aim skipped: player mouse-axis signature mismatch");
        return false;
    }
    return install_group(module,
        "mouse aim skipped: player look device check unavailable",
        look_device_sites,
        replacement);
}
} // namespace fallout3_adapter::detail
