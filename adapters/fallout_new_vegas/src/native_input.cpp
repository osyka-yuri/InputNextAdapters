#include "native_input.hpp"

#include "diagnostics.hpp"
#include "native_input_sites.hpp"
#include "native_state.hpp"
#include "nvse_sdk.hpp"

#include <fallout_gamebryo/native_hook_patching.hpp>
#include <fallout_gamebryo/native_input.hpp>
#include <fallout_gamebryo/native_runtime.hpp>

#include <Windows.h>

#include <array>
#include <bit>
#include <cstdint>

namespace fallout_new_vegas {
namespace {
using fallout_gamebryo::CallPatch;
using fallout_gamebryo::hook_address;
using fallout_gamebryo::HookInstallStatus;
using fallout_gamebryo::verify_bytes;

struct InputGlobals;

void __fastcall update_input(InputGlobals* globals, [[maybe_unused]] void* edx) {
    using Update = void(__thiscall*)(InputGlobals*);
    std::bit_cast<Update>(input::poll.target)(globals);
    NativeState::instance().on_input_update(globals);
}

[[nodiscard]] bool
set_controller_disabled(InterfaceManager& manager, bool disabled, bool& skip_logged) noexcept {
    if (!input::can_refresh_prompts(manager.menuRoot)) {
        if (!skip_logged) {
            skip_logged = true;
            log("input mode switch skipped because the UI tile tree could not be validated for "
                "prompt refresh");
        }
        return false;
    }
    skip_logged = false;
    using SetDisabled = void(__thiscall*)(InterfaceManager*, bool);
    std::bit_cast<SetDisabled>(input::set_controller)(&manager, disabled);
    return true;
}

bool __cdecl gamepad_look() noexcept {
    using GamepadEnabled = bool(__cdecl*)();
    return std::bit_cast<GamepadEnabled>(input::look.target)() &&
           !NativeState::instance().use_mouse_look();
}

[[nodiscard]] bool compatible_input(HMODULE module) noexcept {
    return std::bit_cast<std::uintptr_t>(module) == 0x00400000U &&
           verify_bytes(module, 0x007FDF30U, input::input_singleton_bytes) &&
           verify_bytes(module, input::poll.target, input::update_pad_bytes) &&
           verify_bytes(module, input::look.target, input::controller_enabled_bytes) &&
           verify_bytes(module, input::mouse_branch, input::mouse_axes_bytes) &&
           verify_bytes(module, input::read_mouse + 0x23U, input::read_mouse_bytes) &&
           verify_bytes(module, input::set_controller, input::set_controller_bytes) &&
           verify_bytes(module, 0x00719685U, input::refresh_menu_bytes);
}
} // namespace

void NativeState::on_input_update(const void* globals) noexcept {
    if (!loop_.active() || !fallout_gamebryo::foreground_process()) {
        input_route_ = {};
        return;
    }
    auto* const manager = InterfaceManager::GetSingleton();
    if (!manager || !manager->menuRoot || !manager->unk0A0) {
        input_route_ = {};
        return;
    }
    input_route_ = fallout_gamebryo::sync_input(
        globals,
        input::bindings,
        true,
        input_route_,
        [this] noexcept { return output_.gyro_aim_active(); },
        [this, manager](bool disabled) noexcept {
            return set_controller_disabled(*manager, disabled, prompt_skip_logged_);
        });
}

bool NativeState::use_mouse_look() const noexcept {
    return input_route_.mouse_look && loop_.active() && fallout_gamebryo::foreground_process();
}

void install_input_hooks() noexcept {
    auto* const module = GetModuleHandleW(nullptr);
    if (!compatible_input(module)) {
        log("input hooks skipped because the game input or camera code differs from FalloutNV "
            "1.4.0.525");
        return;
    }
    // DeferredInit runs on the same thread as both calls. Installing the camera
    // first keeps it on the original branch until a successful input poll.
    const std::array patches{
        CallPatch{.site = input::look, .replacement = hook_address(&gamepad_look)},
        CallPatch{.site = input::poll, .replacement = hook_address(&update_input)}};
    if (!fallout_gamebryo::pin_module(patches.front().replacement)) {
        log("input hooks skipped because the plugin could not be pinned");
        return;
    }
    const auto result = fallout_gamebryo::install_group(module, patches);
    if (result != HookInstallStatus::installed) {
        log(result == HookInstallStatus::rollback_failed
                ? "input hooks inactive, camera call could not be restored"
                : "input hooks skipped because the camera or frame poll call could not be updated");
        return;
    }
    log("automatic keyboard/mouse and gamepad switching with gyro aim active");
}
} // namespace fallout_new_vegas
