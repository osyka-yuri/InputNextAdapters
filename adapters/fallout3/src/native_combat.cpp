#include "native_combat.hpp"

#include "runtime_layout.hpp"

#include <fallout_gamebryo/combat.hpp>
#include <fallout_gamebryo/model.hpp>

#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>

namespace fallout3_adapter {
namespace {
using fallout_gamebryo::HitObservation;
using fallout_gamebryo::PlayerReaction;
using fallout_gamebryo::WeaponClass;

constexpr std::uint32_t rock_it_launcher_form_id = 0x0000434BU;

namespace weapon_type = fallout_gamebryo::weapon_type_code;

[[nodiscard]] std::uintptr_t
hit_identity(const ActorHitData& hit, const HitForms& forms, bool explosion) noexcept {
    const auto reference = std::bit_cast<std::uintptr_t>(hit.projectile);
    return fallout_gamebryo::normalize_fists_hit_reference(forms,
        reference,
        std::bit_cast<std::uintptr_t>(hit.source),
        explosion);
}

} // namespace

WeaponClass classify_weapon(const TESObjectWEAP* weapon) noexcept {
    if (weapon == nullptr) {
        return WeaponClass::none;
    }
    if (weapon->ref_id == rock_it_launcher_form_id) {
        return WeaponClass::launcher;
    }
    // Multi-pellet ballistic weapons (shotguns) share small/big guns skills; exclude melee,
    // unarmed, thrown, launcher, and energy splitters (Tri-Beam Laser Rifle, Metal Blaster).
    const bool ballistic_firearm = weapon->e_weapon_type == weapon_type::one_hand_pistol ||
                                   weapon->e_weapon_type == weapon_type::two_hand_rifle ||
                                   weapon->e_weapon_type == weapon_type::two_hand_automatic ||
                                   weapon->e_weapon_type == weapon_type::two_hand_handle;
    if (ballistic_firearm && weapon->num_projectiles > 1U &&
        (weapon->weapon_skill == actor_val::small_guns ||
            weapon->weapon_skill == actor_val::big_guns)) {
        return WeaponClass::shotgun;
    }
    if (weapon->e_weapon_type == weapon_type::two_hand_handle) {
        // Verified across Fallout3.esm and all 5 DLCs: every type-8 weapon is a heavy weapon.
        return WeaponClass::heavy;
    }
    return fallout_gamebryo::classify_common_weapon_type(weapon->e_weapon_type);
}

std::optional<NativeSignal> read_hit_signal(const ActorHitData& hit,
    const HitForms& forms,
    bool incoming,
    bool force_explosion) noexcept {
    if (!std::isfinite(hit.health_dmg)) {
        return std::nullopt;
    }
    const auto reference = hit_identity(hit, forms, force_explosion);
    return fallout_gamebryo::make_hit_signal(HitObservation{.forms = forms,
        .reference = reference,
        .incoming = incoming,
        .explosion = force_explosion,
        .confirmed_damage = hit.health_dmg > 0.0F,
        .critical = (hit.flags & hit_flags::is_critical) != 0U,
        .sneak_critical = (hit.flags & hit_flags::is_sneak_attack_critical) != 0U,
        .crippled = (hit.flags & hit_flags::cripple_part_mask) != 0U,
        .target_blocking = (hit.flags & hit_flags::target_is_blocking) != 0U,
        .attacker_present = hit.source != nullptr,
        .weapon_present = hit.weapon != nullptr});
}

std::optional<PlayerReaction> read_player_reaction(const ReactionState& state) noexcept {
    return fallout_gamebryo::decode_player_reaction(state, anim_action::stagger);
}
} // namespace fallout3_adapter
