#include <fallout_gamebryo/game_sample.hpp>

#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <optional>

namespace fallout_gamebryo {
std::optional<float> radiation_fraction(float dose) noexcept {
    if (!std::isfinite(dose) || dose < 0.0F) {
        return std::nullopt;
    }
    return std::min(dose / 1000.0F, 1.0F);
}

std::optional<std::uint32_t> radiation_sources(std::initializer_list<float> rates) noexcept {
    bool exposed = false;
    for (const float rate : rates) {
        if (!std::isfinite(rate)) {
            return std::nullopt;
        }
        exposed = exposed || rate > 0.0F;
    }
    return static_cast<std::uint32_t>(exposed);
}

GameSample make_game_sample(ObservationFacts facts,
    const ModeSample& context,
    PlayerAnimation animation,
    std::optional<ReactionState> reaction,
    std::uint32_t movement_flags) noexcept {
    facts.mode = context.mode;
    facts.menu = context.menu;
    if (facts.weapon.kind == WeaponClass::none && animation == PlayerAnimation::melee_attack) {
        facts.weapon.kind = WeaponClass::unarmed;
    }
    if (facts.movement) {
        facts.movement->gait = gait_from_movement_flags(movement_flags, facts.movement->airborne);
    }
    return {.observation = make_observation(facts),
        .vats_selection = context.selection,
        .raw_reaction = reaction,
        .animation = animation,
        .sneaking = is_sneaking(movement_flags)};
}
} // namespace fallout_gamebryo
