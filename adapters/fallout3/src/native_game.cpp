#include "native_game.hpp"

#include "live_probes.hpp"
#include "native_player.hpp"
#include "runtime_image.hpp"
#include "runtime_layout.hpp"

#include <fallout_gamebryo/game_menu.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>

#include <bit>
#include <cstdint>

namespace fallout3_adapter {
namespace {
[[nodiscard]] bool is_menu_mode() noexcept {
    const auto* const* slot = std::bit_cast<InterfaceManager* const*>(addresses::interface_manager);
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    const auto* iface = *slot;
    return iface != nullptr && iface->flags != 0U && iface->menu_mode_flag != 1U;
}

[[nodiscard]] std::uint32_t read_vats_mode() noexcept {
    const auto* mode = std::bit_cast<const std::uint32_t*>(addresses::vats_camera_mode);
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    return *mode;
}
} // namespace

PlayerCharacter* current_player() noexcept {
    if (!runtime_image_matches()) {
        return nullptr;
    }
    auto* const* slot = std::bit_cast<PlayerCharacter* const*>(addresses::the_player);
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    return *slot;
}

bool is_menu_visible(std::uint32_t type) noexcept {
    constexpr auto first_menu = 0x3E9U;
    constexpr auto visibility_count = 0x3CU;
    if (!runtime_image_matches() || type < first_menu) {
        return false;
    }
    const auto index = type - first_menu;
    if (index >= visibility_count) {
        return false;
    }
    // Fallout3.exe 0x0061AD1D indexes g_MenuVisibilityArray directly by menuType.
    const auto* flags = std::bit_cast<const std::uint8_t*>(addresses::menu_visibility_array);
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    return flags[type] != 0U;
}

bool is_terminal_menu_visible() noexcept {
    return is_menu_visible(fallout_gamebryo::menu_type::computers) ||
           is_menu_visible(fallout_gamebryo::menu_type::hacking);
}

GameSample sample_game(fallout_gamebryo::ObservationFacts facts, LiveProbes* probes) noexcept {
    if (probes != nullptr) {
        *probes = {};
    }
    auto* const player = current_player();
    const auto player_id = form_id(player);
    if (player == nullptr || player->base_process == nullptr ||
        player->base_process->vtable == nullptr || player_id == 0U) {
        return {.observation = make_observation(facts)};
    }
    facts.player = player_id;
    const auto context = fallout_gamebryo::observe_mode(read_vats_mode(),
        {.id = repair_services_menu, .menu = fallout_gamebryo::Menu::repair},
        is_menu_visible,
        is_menu_mode);
    return sample_player(*player, facts, context, probes);
}
} // namespace fallout3_adapter
