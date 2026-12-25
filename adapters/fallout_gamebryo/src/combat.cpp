#include <fallout_gamebryo/combat.hpp>

#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <cstdint>
#include <optional>

namespace fallout_gamebryo {
namespace {
constexpr std::uint32_t fists_form_id = 0x000001F4U;
enum class KnockedState : std::uint8_t { steady = 0U, down = 1U, ragdolled = 2U, unconscious = 3U };

[[nodiscard]] HitOutcome outgoing_hit(const HitObservation& hit) noexcept {
    if (hit.sneak_critical) {
        return HitOutcome::sneak_critical;
    }
    return hit.critical ? HitOutcome::critical : HitOutcome::ordinary;
}

[[nodiscard]] HitOutcome incoming_hit(const HitObservation& hit) noexcept {
    if (hit.crippled) {
        return HitOutcome::crippled;
    }
    const bool melee_contact = hit.weapon_present && hit.forms.weapon != 0U &&
                               (hit.forms.weapon_class == WeaponClass::melee ||
                                   hit.forms.weapon_class == WeaponClass::unarmed);
    const bool confirmed_block = hit.target_blocking && !hit.explosion && hit.reference == 0U &&
                                 hit.attacker_present && hit.forms.source != 0U &&
                                 hit.forms.source != hit.forms.target && melee_contact;
    return confirmed_block ? HitOutcome::blocked : HitOutcome::ordinary;
}
} // namespace

WeaponClass classify_common_weapon_type(const std::uint32_t weapon_type) noexcept {
    // Values match both Gamebryo SDKs; type 8 and 13 intentionally remain adapter-specific.
    switch (weapon_type) {
    case weapon_type_code::hand_to_hand_melee:
        return WeaponClass::unarmed;
    case weapon_type_code::one_hand_melee:
    case weapon_type_code::two_hand_melee:
        return WeaponClass::melee;
    case weapon_type_code::one_hand_pistol:
        return WeaponClass::pistol;
    case weapon_type_code::one_hand_pistol_energy:
    case weapon_type_code::two_hand_rifle_energy:
        return WeaponClass::energy;
    case weapon_type_code::two_hand_rifle:
    case weapon_type_code::two_hand_automatic:
        return WeaponClass::rifle;
    case weapon_type_code::two_hand_launcher:
        return WeaponClass::launcher;
    case weapon_type_code::one_hand_grenade:
    case weapon_type_code::one_hand_mine:
    case weapon_type_code::one_hand_lunchbox_mine:
        return WeaponClass::thrown;
    default:
        return WeaponClass::generic_firearm;
    }
}

std::uintptr_t normalize_fists_hit_reference(const HitForms& forms,
    const std::uintptr_t reference,
    const std::uintptr_t attacker,
    const bool explosion) noexcept {
    const bool stock_fists =
        forms.weapon == fists_form_id && forms.weapon_class == WeaponClass::unarmed;
    return !explosion && stock_fists && reference == attacker ? 0U : reference;
}

NativeSignal make_hit_signal(const HitObservation& hit) noexcept {
    return NativeSignal{.kind = NativeSignalKind::hit_received,
        .source = hit.forms.source,
        .target = hit.forms.target,
        .form = hit.incoming ? 0U : hit.forms.weapon,
        .hit_reference = hit.reference,
        .weapon_class = hit.forms.weapon_class,
        .hit_outcome = hit.incoming ? incoming_hit(hit) : outgoing_hit(hit),
        .confirmed_damage = hit.confirmed_damage,
        .explosion_damage = hit.explosion};
}

std::optional<PlayerReaction> decode_player_reaction(const ReactionState& state,
    const std::int32_t stagger_action) noexcept {
    switch (static_cast<KnockedState>(state.knocked_state)) {
    case KnockedState::steady:
        return state.animation_action == stagger_action ? PlayerReaction::staggered
                                                        : PlayerReaction::steady;
    case KnockedState::down:
    case KnockedState::ragdolled:
    case KnockedState::unconscious:
        return PlayerReaction::knocked_down;
    default:
        return std::nullopt;
    }
}
} // namespace fallout_gamebryo
