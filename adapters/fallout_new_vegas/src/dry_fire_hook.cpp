#include "dry_fire_hook.hpp"

#include "diagnostics.hpp"
#include "native_state.hpp"

#include <fallout_gamebryo/call_site.hpp>
#include <fallout_gamebryo/native_hook_patching.hpp>

#include <Windows.h>

#include <array>
#include <bit>
#include <cstdint>

namespace fallout_new_vegas {
namespace {
// FalloutNV 1.4.0.525 skips this Attack check for actors other than the player.
constexpr std::uintptr_t image_base = 0x00400000;
constexpr std::uintptr_t attack_sequence = 0x00893C63;
constexpr std::uintptr_t read_control = 0x00A24660;
// clang-format off
constexpr std::array<std::uint8_t, 36> original_sequence{
    0x3B, 0x05, 0x3C, 0xEA, 0x1D, 0x01, 0x0F, 0x94, 0xC1, 0x88, 0x4D, 0xC7,
    0x0F, 0xB6, 0x55, 0xC7, 0x85, 0xD2, 0x74, 0x1C, 0x6A, 0x01, 0x6A, 0x04,
    0x8B, 0x4D, 0xC8, 0xE8, 0xDD, 0x09, 0x19, 0x00, 0x85, 0xC0, 0x75, 0x0C};
// clang-format on
constexpr fallout_gamebryo::CallSite dry_fire_site{.start = attack_sequence,
    .call_offset = 0x1BU,
    .target = read_control,
    .expected = original_sequence};
constexpr auto incompatible_call =
    "dry-fire feedback unavailable because the game call differs from FalloutNV 1.4.0.525";

struct InputState;
using ReadControl = std::int32_t(__thiscall*)(InputState*, std::int32_t, std::int32_t);

std::int32_t __fastcall read_empty_weapon_attack(InputState* input,
    [[maybe_unused]] void* edx,
    std::int32_t control,
    std::int32_t state) {
    const auto original = std::bit_cast<ReadControl>(read_control);
    const auto pressed = original(input, control, state);
    if (pressed != 0) {
        NativeState::instance().on_dry_fire();
    }
    return pressed;
}

} // namespace

void install_dry_fire_hook() noexcept {
    auto* const module = GetModuleHandleW(nullptr);
    if (std::bit_cast<std::uintptr_t>(module) != image_base) {
        log(incompatible_call);
        return;
    }

    // A game call can reach the callback until process exit. Keep its code mapped for that lifetime.
    const auto target = fallout_gamebryo::hook_address(&read_empty_weapon_attack);
    if (!fallout_gamebryo::pin_module(target)) {
        log("dry-fire feedback unavailable because the plugin could not be pinned");
        return;
    }

    const std::array patches{
        fallout_gamebryo::CallPatch{.site = dry_fire_site, .replacement = target}};
    const auto status = fallout_gamebryo::install_group(module, patches);
    switch (status) {
    case fallout_gamebryo::HookInstallStatus::installed:
        log("native dry-fire source ready");
        break;
    case fallout_gamebryo::HookInstallStatus::incompatible_site:
    case fallout_gamebryo::HookInstallStatus::signature_changed:
        log(incompatible_call);
        break;
    case fallout_gamebryo::HookInstallStatus::protection_change_failed:
    case fallout_gamebryo::HookInstallStatus::protection_restore_failed:
        log("dry-fire feedback unavailable because the game call could not be updated");
        break;
    case fallout_gamebryo::HookInstallStatus::instruction_cache_flush_failed:
        log("dry-fire feedback unavailable because flushing the updated game call failed");
        break;
    case fallout_gamebryo::HookInstallStatus::rollback_failed:
        log("dry-fire feedback unavailable because the failed game call could not be restored");
        break;
    }
}
} // namespace fallout_new_vegas
