#include "native_hooks.hpp"

#include "native_hook_patching.hpp"
#include "native_hook_signatures.hpp"
#include "native_hook_sites.hpp"
#include "native_input_hooks.hpp"

#include "diagnostics.hpp"
#include "native_game.hpp"
#include "native_state.hpp"
#include "runtime_layout.hpp"

#include <Windows.h>

#include <bit>
#include <cstdint>

namespace fallout3_adapter {
namespace {
using detail::hook_address;
using detail::install_group;
using detail::pin_self;

using MainLoopFn = void(__thiscall*)(void*);
using ReadControlFn = std::int32_t(__thiscall*)(void*, std::int32_t, std::int32_t);
using HandleHitFn = void(__thiscall*)(Actor*, ActorHitData*);
using AttackFn = bool(__thiscall*)(Actor*, std::uint32_t);
using PlaySoundFn = bool(__thiscall*)(void*, bool);
using FormatStringFn = std::uint32_t(__cdecl*)(void*, const char*, const char*, const char*);
using RepairFn = void(__thiscall*)(Actor*, TESForm*, std::int32_t);
using EquipItemFn = void(__thiscall*)(Actor*, TESForm*, std::int32_t, void*, bool, bool, bool);
using ModMiscStatFn = void(__cdecl*)(std::int32_t, std::int32_t);

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void __fastcall hook_main_loop(void* os_globals, [[maybe_unused]] void* edx) {
    std::bit_cast<MainLoopFn>(detail::target_main_loop)(os_globals);
    NativeState::instance().on_main_loop();
}

std::int32_t __fastcall
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) - Required by the game's __thiscall ABI.
hook_dry_fire(void* input, [[maybe_unused]] void* edx, std::int32_t control, std::int32_t state) {
    const auto pressed =
        std::bit_cast<ReadControlFn>(detail::target_dry_fire)(input, control, state);
    if (pressed != 0) {
        NativeState::instance().on_dry_fire();
    }
    return pressed;
}

void __fastcall hook_handle_hit(Actor* target, [[maybe_unused]] void* edx, ActorHitData* hit) {
    if (hit != nullptr) {
        NativeState::instance().on_hit(target, *hit, false);
    }
    std::bit_cast<HandleHitFn>(detail::target_handle_hit)(target, hit);
}

void __fastcall
hook_handle_hit_explosion(Actor* target, [[maybe_unused]] void* edx, ActorHitData* hit) {
    if (hit != nullptr) {
        NativeState::instance().on_hit(target, *hit, true);
    }
    std::bit_cast<HandleHitFn>(detail::target_handle_hit)(target, hit);
}

bool __fastcall hook_attack(Actor* actor, [[maybe_unused]] void* edx, std::uint32_t anim_group) {
    const bool succeeded = std::bit_cast<AttackFn>(detail::target_attack)(actor, anim_group);
    NativeState::instance().on_attack(actor, anim_group, succeeded);
    return succeeded;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
bool __fastcall hook_lockpick_break(void* sound_handle, [[maybe_unused]] void* edx, bool arg) {
    const bool played = std::bit_cast<PlaySoundFn>(detail::target_play_sound)(sound_handle, arg);
    NativeState::instance().on_lockpick_broken();
    return played;
}

std::uint32_t __cdecl
hook_terminal_failure(void* dst, const char* fmt, const char* first, const char* second) {
    const auto result =
        std::bit_cast<FormatStringFn>(detail::target_terminal_format)(dst, fmt, first, second);
    NativeState::instance().on_terminal_failure();
    return result;
}

void __fastcall
hook_repair(Actor* actor, [[maybe_unused]] void* edx, TESForm* item, std::int32_t amount) {
    std::bit_cast<RepairFn>(detail::target_repair)(actor, item, amount);
    NativeState::instance().on_repair(actor, item);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
bool __fastcall hook_repair_self(void* sound_handle, [[maybe_unused]] void* edx, bool arg) {
    const bool played = std::bit_cast<PlaySoundFn>(detail::target_play_sound)(sound_handle, arg);
    NativeState::instance().on_repair(current_player(), nullptr);
    return played;
}

void __fastcall hook_equip(Actor* actor,
    [[maybe_unused]] void* edx,
    TESForm* item,
    std::int32_t count,
    void* extra_data,
    bool no_equip_message,
    bool force_equip,
    bool play_sound) {
    std::bit_cast<EquipItemFn>(detail::target_equip)(actor,
        item,
        count,
        extra_data,
        no_equip_message,
        force_equip,
        play_sound);
    NativeState::instance().on_equip(actor, item);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void __fastcall hook_update_input(void* input, [[maybe_unused]] void* edx) {
    std::bit_cast<detail::UpdateInputFn>(addresses::update_input)(input);
    NativeState::instance().on_input_update(input);
}

bool __cdecl hook_gamepad_look() noexcept {
    using GamepadEnabledFn = bool(__cdecl*)();
    return std::bit_cast<GamepadEnabledFn>(detail::target_gamepad_enabled)() &&
           !NativeState::instance().use_mouse_look();
}

void __cdecl hook_misc_stat(std::int32_t stat_id, std::int32_t delta) {
    std::bit_cast<ModMiscStatFn>(detail::target_misc_stat)(stat_id, delta);
    NativeState::instance().on_misc_stat(stat_id, delta);
}

void install_optional_hooks(HMODULE module,
    HookStatus& status,
    bool allow_keyboard_mouse_with_gamepad) noexcept {
    status.dry_fire = install_group(module,
        "hook unavailable: DryFire",
        detail::dry_fire_sites,
        hook_address(&hook_dry_fire));
    const bool standard_hit = install_group(module,
        "hook unavailable: Actor::HandleHit",
        detail::hit_sites,
        hook_address(&hook_handle_hit));
    const bool explosion_hit = install_group(module,
        "hook unavailable: Explosion::HandleHit",
        detail::explosion_hit_sites,
        hook_address(&hook_handle_hit_explosion));
    status.hit = standard_hit && explosion_hit;
    status.attack = install_group(module,
        "hook unavailable: Actor::Attack",
        detail::attack_sites,
        hook_address(&hook_attack));
    status.lockpick_break = install_group(module,
        "hook unavailable: LockPickBreak",
        detail::lockpick_sites,
        hook_address(&hook_lockpick_break));
    status.terminal_failure = install_group(module,
        "hook unavailable: TerminalFailure",
        detail::terminal_sites,
        hook_address(&hook_terminal_failure));
    const bool service_repair = install_group(module,
        "hook unavailable: RepairServices",
        detail::repair_sites,
        hook_address(&hook_repair));
    const bool self_repair = install_group(module,
        "hook unavailable: RepairMenu",
        detail::repair_self_sites,
        hook_address(&hook_repair_self));
    status.repair = service_repair && self_repair;
    status.equip = install_group(module,
        "hook unavailable: Actor::EquipItem",
        detail::equip_sites,
        hook_address(&hook_equip));
    status.misc_stat = install_group(module,
        "hook unavailable: ModPCMiscStat",
        detail::misc_stat_sites,
        hook_address(&hook_misc_stat));
    if (allow_keyboard_mouse_with_gamepad) {
        status.keyboard_mouse_bypass =
            detail::install_keyboard_mouse_bypass(module, hook_address(&hook_update_input));
        status.mouse_aim = status.keyboard_mouse_bypass &&
                           detail::install_mouse_aim(module, hook_address(&hook_gamepad_look));
    } else {
        log("keyboard and mouse input alongside gamepad disabled by configuration");
    }
}
} // namespace

HookStatus install_native_hooks(const bool allow_keyboard_mouse_with_gamepad) noexcept {
    auto* const module = GetModuleHandleW(nullptr);
    if (std::bit_cast<std::uintptr_t>(module) != addresses::image_base) {
        log("native hooks skipped because host image base differs from Fallout3.exe 1.7.0.3");
        return {};
    }
    if (!pin_self()) {
        log("native hooks skipped because plugin module could not be pinned");
        return {};
    }

    return detail::install_hook_groups(
        [&] noexcept {
            return install_group(module,
                "hook unavailable: MainGameLoop",
                detail::main_loop_sites,
                hook_address(&hook_main_loop));
        },
        [&](HookStatus& status) noexcept {
            install_optional_hooks(module, status, allow_keyboard_mouse_with_gamepad);
        });
}
} // namespace fallout3_adapter
