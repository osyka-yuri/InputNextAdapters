#pragma once

#include "nvse_sdk.hpp"

#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <cstdint>
#include <optional>

namespace fallout_new_vegas {
using fallout_gamebryo::HitForms;
using fallout_gamebryo::NativeSignal;
using fallout_gamebryo::ReactionState;

struct WeaponClassificationFacts {
    std::uint32_t form_id{};
    std::uint32_t type{};
    std::uint32_t projectiles{};
    std::uint32_t weapon_skill{};
};

[[nodiscard]] fallout_gamebryo::WeaponClass classify_weapon(
    const WeaponClassificationFacts& weapon) noexcept;
[[nodiscard]] fallout_gamebryo::WeaponClass classify_weapon(const TESObjectWEAP* weapon) noexcept;

[[nodiscard]] std::optional<NativeSignal>
read_hit_signal(const ActorHitData& hit, const HitForms& forms, bool incoming) noexcept;

[[nodiscard]] std::optional<fallout_gamebryo::PlayerReaction> read_player_reaction(
    const ReactionState& state) noexcept;
} // namespace fallout_new_vegas
