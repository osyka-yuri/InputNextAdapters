#include "stealth_detection.hpp"

#include <fallout_gamebryo/stealth_detection.hpp>

#include "native_game.hpp"
#include "runtime_image.hpp"
#include "runtime_layout.hpp"

#include <Windows.h>

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <optional>

namespace fallout3_adapter {
namespace {
using TotalDetectionValueFn = std::int32_t(__thiscall*)(void*, Actor*, bool);

// Verified prologue of ActorProcessManager::TotalDetectionValue (0x00790D80) in
// Fallout3.exe 1.7.0.3 (SHA-256 df9f0e1e...); stops before the security cookie load.
constexpr std::array<std::uint8_t, 21> sig_total_detection_value{0x6A,
    0xFF,
    0x68,
    0xF8,
    0xE9,
    0xC6,
    0x00,
    0x64,
    0xA1,
    0x00,
    0x00,
    0x00,
    0x00,
    0x50,
    0x83,
    0xEC,
    0x1C,
    0x53,
    0x55,
    0x56,
    0x57};

using fallout_gamebryo::DetectionState;

std::optional<DetectionState> read_player_detection() noexcept {
    // TotalDetectionValue (0x00790D80) can mutate player+0x584 (stealth_alerted).
    // NOLINTNEXTLINE(misc-const-correctness)
    auto* const player = current_player();
    if (player == nullptr || player->parent_cell == nullptr || player->base_process == nullptr ||
        player->base_process->process_level != process_level::high) {
        return std::nullopt;
    }
    const bool unseen = player->stealth_unseen != 0U;
    const bool in_combat = player->stealth_in_combat != 0U;
    if (in_combat || unseen) {
        return fallout_gamebryo::classify_detection(unseen, in_combat, 0);
    }
    // Mirrors HUDMainMenu::UpdateSneakMeter (0x006447B0): check player+0x584, then call
    // ActorProcessManager::TotalDetectionValue (0x00790D80 on inline singleton 0x0107C0A0).
    if (player->stealth_alerted != 0U) {
        return DetectionState::caution;
    }
    const auto total = std::bit_cast<TotalDetectionValueFn>(
        addresses::total_detection_value)(std::bit_cast<void*>(addresses::actor_process_manager),
        player,
        false);
    // Mirrors HUDMainMenu::UpdateSneakMeter (0x0064491B): total <= 0 reports hidden without
    // re-checking player+0x584; positive totals distinguish caution vs detected via +0x584.
    if (total <= 0) {
        return DetectionState::hidden;
    }
    return player->stealth_alerted != 0U ? DetectionState::caution : DetectionState::detected;
}
} // namespace

fallout_gamebryo::StealthDetection::Reader native_stealth_reader() noexcept {
    auto* const module = GetModuleHandleW(nullptr);
    if (std::bit_cast<std::uintptr_t>(module) != addresses::image_base) {
        return nullptr;
    }
    if (!is_executable_code_region(module,
            {.base_address = addresses::total_detection_value,
                .size = sig_total_detection_value.size()})) {
        return nullptr;
    }
    const auto* const code = std::bit_cast<const std::uint8_t*>(addresses::total_detection_value);
    if (std::memcmp(code, sig_total_detection_value.data(), sig_total_detection_value.size()) !=
        0) {
        return nullptr;
    }
    return &read_player_detection;
}
} // namespace fallout3_adapter
