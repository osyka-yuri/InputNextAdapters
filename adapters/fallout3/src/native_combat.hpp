#pragma once

#include <fallout_gamebryo/model.hpp>

#include <fallout_gamebryo/signals.hpp>

#include <cstdint>
#include <optional>

namespace fallout3_adapter {
struct ActorHitData;
struct TESObjectWEAP;

namespace hit_flags {
// Verified in Fallout3.exe 1.7.0.3 (0x007C2B76..0x007C3247) and live runs.
inline constexpr std::uint32_t target_is_blocking = 0x0001U;
inline constexpr std::uint32_t is_critical = 0x0004U;
inline constexpr std::uint32_t cripple_part_mask = 0x0080U;
inline constexpr std::uint32_t is_sneak_attack_critical = 0x0400U;
// No explosion bit is written to ActorHitData::flags in Fallout3.exe 1.7.0.3; explosions are
// flagged solely by the dedicated Explosion::HandleHit wrapper (force_explosion = true).
} // namespace hit_flags

using fallout_gamebryo::HitForms;
using fallout_gamebryo::NativeSignal;
using fallout_gamebryo::ReactionState;

[[nodiscard]] fallout_gamebryo::WeaponClass classify_weapon(const TESObjectWEAP* weapon) noexcept;

[[nodiscard]] std::optional<NativeSignal> read_hit_signal(const ActorHitData& hit,
    const HitForms& forms,
    bool incoming,
    bool force_explosion = false) noexcept;

[[nodiscard]] std::optional<fallout_gamebryo::PlayerReaction> read_player_reaction(
    const ReactionState& state) noexcept;
} // namespace fallout3_adapter
