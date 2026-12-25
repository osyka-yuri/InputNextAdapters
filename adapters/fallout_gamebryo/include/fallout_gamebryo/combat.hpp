#pragma once

#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <cstdint>
#include <optional>

namespace fallout_gamebryo {
namespace weapon_type_code {
inline constexpr std::uint32_t hand_to_hand_melee = 0U;
inline constexpr std::uint32_t one_hand_melee = 1U;
inline constexpr std::uint32_t two_hand_melee = 2U;
inline constexpr std::uint32_t one_hand_pistol = 3U;
inline constexpr std::uint32_t one_hand_pistol_energy = 4U;
inline constexpr std::uint32_t two_hand_rifle = 5U;
inline constexpr std::uint32_t two_hand_automatic = 6U;
inline constexpr std::uint32_t two_hand_rifle_energy = 7U;
inline constexpr std::uint32_t two_hand_handle = 8U;
inline constexpr std::uint32_t two_hand_launcher = 9U;
inline constexpr std::uint32_t one_hand_grenade = 10U;
inline constexpr std::uint32_t one_hand_mine = 11U;
inline constexpr std::uint32_t one_hand_lunchbox_mine = 12U;
} // namespace weapon_type_code

struct HitObservation {
    HitForms forms;
    std::uintptr_t reference{};
    bool incoming{};
    bool explosion{};
    bool confirmed_damage{};
    bool critical{};
    bool sneak_critical{};
    bool crippled{};
    bool target_blocking{};
    bool attacker_present{};
    bool weapon_present{};
};

[[nodiscard]] WeaponClass classify_common_weapon_type(std::uint32_t weapon_type) noexcept;
[[nodiscard]] std::uintptr_t normalize_fists_hit_reference(const HitForms& forms,
    std::uintptr_t reference,
    std::uintptr_t attacker,
    bool explosion) noexcept;
[[nodiscard]] NativeSignal make_hit_signal(const HitObservation& hit) noexcept;
[[nodiscard]] std::optional<PlayerReaction> decode_player_reaction(const ReactionState& state,
    std::int32_t stagger_action) noexcept;
} // namespace fallout_gamebryo
