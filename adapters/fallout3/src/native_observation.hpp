#pragma once

#include "runtime_layout.hpp"

#include <fallout_gamebryo/game_sample.hpp>

#include <cstdint>

namespace fallout3_adapter {
[[nodiscard]] constexpr bool is_reload_action(std::int32_t action) noexcept {
    return action == anim_action::reload;
}

[[nodiscard]] constexpr fallout_gamebryo::PlayerAnimation classify_animation(
    std::int32_t action) noexcept {
    using fallout_gamebryo::PlayerAnimation;
    if (action >= anim_action::attack && action <= anim_action::attack_follow_through) {
        return PlayerAnimation::melee_attack;
    }
    return action == anim_action::wait_for_special_idle ? PlayerAnimation::special_idle
                                                        : PlayerAnimation::other;
}
} // namespace fallout3_adapter
