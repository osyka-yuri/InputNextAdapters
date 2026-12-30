#pragma once

#include "event_reducer.hpp"

#include <fallout_gamebryo/model.hpp>

#include <cstdint>
#include <optional>

namespace fallout3_adapter {
struct AmmoSpend {
    GameSignal signal;
    std::uint32_t before{};
    std::uint32_t after{};
};

// Compare magazines only across uninterrupted frames of the same drawn weapon.
[[nodiscard]] inline std::optional<AmmoSpend> ammo_spend(
    const fallout_gamebryo::Observation& current,
    const std::optional<fallout_gamebryo::Observation>& previous) noexcept {
    const auto& weapon = current.weapon;
    if (!previous || !weapon.drawn || !previous->weapon.drawn || weapon.id == 0U ||
        weapon.id != previous->weapon.id || !fallout_gamebryo::is_firearm(weapon.kind) ||
        !weapon.loaded_ammo || !previous->weapon.loaded_ammo ||
        *weapon.loaded_ammo >= *previous->weapon.loaded_ammo) {
        return std::nullopt;
    }
    return AmmoSpend{.signal = {.kind = GameSignalKind::ammo_spent,
                         .source = current.player,
                         .form = weapon.id,
                         .weapon_class = weapon.kind,
                         .automatic = weapon.automatic,
                         .has_ammo_tracking = true},
        .before = *previous->weapon.loaded_ammo,
        .after = *weapon.loaded_ammo};
}
} // namespace fallout3_adapter
