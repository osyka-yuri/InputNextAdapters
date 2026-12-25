#pragma once

#include <fallout_gamebryo/model.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace fallout_gamebryo {
// Both games use ActorMover::MovementFlags for ground movement.
namespace actor_movement {
inline constexpr std::uint32_t direction_mask = 0x0FU;
inline constexpr std::uint32_t walking = 0x100U;
inline constexpr std::uint32_t running = 0x200U;
inline constexpr std::uint32_t sneaking = 0x400U;
inline constexpr std::uint32_t swimming = 0x800U;
} // namespace actor_movement

[[nodiscard]] constexpr bool is_sneaking(std::uint32_t flags) noexcept {
    return (flags & (actor_movement::sneaking | actor_movement::swimming)) ==
           actor_movement::sneaking;
}

[[nodiscard]] constexpr Gait gait_from_movement_flags(std::uint32_t flags, bool airborne) noexcept {
    if (airborne || (flags & actor_movement::direction_mask) == 0U ||
        (flags & actor_movement::swimming) != 0U) {
        return Gait::none;
    }
    if (is_sneaking(flags)) {
        return Gait::sneak;
    }
    if ((flags & actor_movement::running) != 0U) {
        return Gait::run;
    }
    return (flags & actor_movement::walking) != 0U ? Gait::walk : Gait::none;
}

// Fallout 3 and xNVSE expose the same V.A.T.S. camera states.
namespace vats_mode {
inline constexpr std::uint32_t target_select = 1U;
inline constexpr std::uint32_t limb_select_or_zoom = 2U;
inline constexpr std::uint32_t playback = 4U;
} // namespace vats_mode

enum class VatsSelection : std::uint8_t { target, limb };

struct ModeSample {
    Mode mode{Mode::unavailable};
    Menu menu{Menu::none};
    std::optional<VatsSelection> selection{std::nullopt};
};

[[nodiscard]] constexpr std::optional<ModeSample> decode_vats(std::uint32_t camera_mode,
    bool menu_visible) noexcept {
    if (camera_mode == vats_mode::playback) {
        return ModeSample{.mode = Mode::vats_playback};
    }
    if (!menu_visible) {
        return std::nullopt;
    }
    switch (camera_mode) {
    case vats_mode::target_select:
        return ModeSample{.mode = Mode::vats_selection, .selection = VatsSelection::target};
    case vats_mode::limb_select_or_zoom:
        return ModeSample{.mode = Mode::vats_selection, .selection = VatsSelection::limb};
    default:
        return ModeSample{.mode = Mode::menu, .menu = Menu::other};
    }
}

struct ObservationFacts {
    MonoTime at;
    std::uint64_t epoch{};
    std::uint64_t frame{};
    std::uint32_t player{};
    Mode mode{Mode::unavailable};
    Menu menu{Menu::none};
    Weapon weapon{};
    TriggerSide attack_trigger{TriggerSide::none};
    TriggerSide aim_trigger{TriggerSide::none};
    std::optional<float> health_current{std::nullopt};
    std::optional<float> health_maximum{std::nullopt};
    std::optional<float> action_points_current{std::nullopt};
    std::optional<float> action_points_maximum{std::nullopt};
    std::optional<float> radiation{std::nullopt};
    std::optional<std::uint32_t> radiation_sources{std::nullopt};
    std::optional<Movement> movement{std::nullopt};
    std::optional<PlayerReaction> reaction{std::nullopt};
    bool focused{};
    bool in_combat{};
    bool aiming{};
    bool reloading{};
};

[[nodiscard]] inline std::optional<float> normalized_value(const std::optional<float>& current,
    const std::optional<float>& maximum) noexcept {
    if (!current || !maximum || !std::isfinite(*current) || !std::isfinite(*maximum) ||
        *maximum <= 0.0F) {
        return std::nullopt;
    }
    return std::clamp(*current / *maximum, 0.0F, 1.0F);
}

[[nodiscard]] inline Observation make_observation(const ObservationFacts& facts) noexcept {
    Observation observation{};
    observation.at = facts.at;
    observation.epoch = facts.epoch;
    observation.frame = facts.frame;
    observation.player = facts.player;
    observation.mode = facts.player == 0U ? Mode::unavailable : facts.mode;
    observation.menu = facts.menu;
    observation.weapon = facts.weapon;
    observation.attack_trigger = facts.attack_trigger;
    observation.aim_trigger = facts.aim_trigger;
    observation.focused = facts.focused;
    observation.in_combat = facts.in_combat;
    observation.aiming = facts.aiming;
    observation.reloading = facts.reloading;

    if (facts.player != 0U && facts.health_current && facts.health_maximum &&
        normalized_value(facts.health_current, facts.health_maximum)) {
        observation.health = LedHealthSample{.current = std::max(0.0F, *facts.health_current),
            .maximum = *facts.health_maximum};
        observation.alive = *facts.health_current > 0.0F;
    }
    observation.action_points_ratio =
        normalized_value(facts.action_points_current, facts.action_points_maximum);
    if (facts.radiation && std::isfinite(*facts.radiation) && *facts.radiation >= 0.0F &&
        *facts.radiation <= 1.0F) {
        observation.radiation = *facts.radiation;
        observation.radiation_sources = facts.radiation_sources;
    }
    if (facts.movement && std::isfinite(facts.movement->height)) {
        observation.movement = facts.movement;
    }
    observation.reaction = facts.player != 0U ? facts.reaction : std::nullopt;
    return observation;
}

[[nodiscard]] inline bool recently_in_terminal(const std::optional<Observation>& observation,
    MonoTime event_at) noexcept {
    return observation && observation->mode == Mode::menu && observation->menu == Menu::terminal &&
           observation->focused && observation->alive && observation->player != 0U &&
           fresh(observation->at, event_at, snapshot_timeout);
}

[[nodiscard]] inline bool should_cancel_pending_shots(const Observation& current,
    const std::optional<Observation>& previous) noexcept {
    const bool combat_mode = current.mode == Mode::gameplay || current.mode == Mode::vats_playback;
    if (!combat_mode || !current.focused || !current.alive || current.reloading) {
        return true;
    }
    return previous &&
           (!previous->focused || !previous->alive || previous->epoch != current.epoch ||
               previous->player != current.player || previous->weapon.id != current.weapon.id ||
               previous->mode != current.mode);
}

class LandingTriggerReadiness final {
public:
    void apply(Observation& current,
        const std::optional<Observation>& previous,
        bool waiting_for_special_idle) noexcept {
        if (!previous || !same_drawn_weapon(current, *previous) || !current.movement ||
            !previous->movement || current.movement->cell != previous->movement->cell) {
            reset();
            return;
        }
        if (current.movement->airborne) {
            grounded_at_.reset();
        } else if (previous->movement->airborne && previous->weapon.ready) {
            grounded_at_ = current.at;
        }
        if (current.weapon.ready) {
            if (preserving_) {
                reset();
            }
            return;
        }
        if (!waiting_for_special_idle) {
            reset();
            return;
        }
        // The recovery idle can start a frame after ground contact.
        const bool just_landed = grounded_at_ && current.at - *grounded_at_ <= snapshot_timeout;
        preserving_ = preserving_ || (just_landed && previous->weapon.ready);
        current.weapon.ready = preserving_;
    }

private:
    [[nodiscard]] static bool same_drawn_weapon(const Observation& current,
        const Observation& previous) noexcept {
        return current.mode == Mode::gameplay && previous.mode == Mode::gameplay &&
               current.focused && previous.focused && current.alive && previous.alive &&
               current.epoch == previous.epoch && current.player == previous.player &&
               current.weapon.id != 0U && current.weapon.id == previous.weapon.id &&
               current.weapon.drawn && previous.weapon.drawn && !current.reloading &&
               !previous.reloading && fresh(previous.at, current.at, snapshot_timeout);
    }

    void reset() noexcept {
        grounded_at_.reset();
        preserving_ = false;
    }

    std::optional<MonoTime> grounded_at_;
    bool preserving_{};
};
} // namespace fallout_gamebryo
