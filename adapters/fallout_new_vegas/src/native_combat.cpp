#include "native_combat.hpp"

#include "nvse_sdk.hpp"

#include <fallout_gamebryo/combat.hpp>
#include <fallout_gamebryo/model.hpp>

#include <nvse/GameProcess.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>

namespace fallout_new_vegas {
namespace {
using fallout_gamebryo::HitObservation;
using fallout_gamebryo::PlayerReaction;
using fallout_gamebryo::WeaponClass;

// ActorHitData flags from the JIP LN NVSE game headers.
constexpr std::uint32_t hit_flag_target_is_blocking = 0x1U;
constexpr std::uint32_t hit_flag_explosion = 0x2000U;

namespace weapon_type = fallout_gamebryo::weapon_type_code;
static_assert(TESObjectWEAP::kWeapType_HandToHandMelee == weapon_type::hand_to_hand_melee);
static_assert(TESObjectWEAP::kWeapType_OneHandMelee == weapon_type::one_hand_melee);
static_assert(TESObjectWEAP::kWeapType_TwoHandMelee == weapon_type::two_hand_melee);
static_assert(TESObjectWEAP::kWeapType_OneHandPistol == weapon_type::one_hand_pistol);
static_assert(TESObjectWEAP::kWeapType_OneHandPistolEnergy == weapon_type::one_hand_pistol_energy);
static_assert(TESObjectWEAP::kWeapType_TwoHandRifle == weapon_type::two_hand_rifle);
static_assert(TESObjectWEAP::kWeapType_TwoHandAutomatic == weapon_type::two_hand_automatic);
static_assert(TESObjectWEAP::kWeapType_TwoHandRifleEnergy == weapon_type::two_hand_rifle_energy);
static_assert(TESObjectWEAP::kWeapType_TwoHandHandle == weapon_type::two_hand_handle);
static_assert(TESObjectWEAP::kWeapType_TwoHandLauncher == weapon_type::two_hand_launcher);
static_assert(TESObjectWEAP::kWeapType_OneHandGrenade == weapon_type::one_hand_grenade);
static_assert(TESObjectWEAP::kWeapType_OneHandMine == weapon_type::one_hand_mine);
static_assert(TESObjectWEAP::kWeapType_OneHandLunchboxMine == weapon_type::one_hand_lunchbox_mine);

[[nodiscard]] std::uintptr_t
hit_identity(const ActorHitData& hit, const HitForms& forms, bool explosion) noexcept {
    // Copy the identity bytes because the engine can store different pointer types here.
    std::uintptr_t reference{};
    static_assert(sizeof(reference) == sizeof(void*));
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access)
    std::memcpy(&reference, static_cast<const void*>(&hit.projectile), sizeof(reference));
    // The union can contain the attacking actor for the stock Fists weapon.
    return fallout_gamebryo::normalize_fists_hit_reference(forms,
        reference,
        reinterpret_cast<std::uintptr_t>(hit.source),
        explosion);
}

} // namespace

WeaponClass classify_weapon(const WeaponClassificationFacts& weapon) noexcept {
    switch (weapon.form_id) {
    case 0x0000433FU: // WeapMinigun
    case 0x001629B6U: // WeapNVMinigunUnique
    case 0x0000432EU: // WeapGatlingLaser
    case 0x0000432DU: // WeapFlamer
    case 0x000906DAU: // WeapNVIncinerator
    case 0x000E2BFCU: // WeapHeavyIncinerator
        return WeaponClass::heavy;
    default:
        break;
    }
    if (weapon.projectiles > 1U &&
        weapon.weapon_skill == static_cast<std::uint32_t>(eActorVal_Guns)) {
        return WeaponClass::shotgun;
    }
    if (weapon.type == weapon_type::two_hand_handle) {
        return WeaponClass::melee;
    }
    if (weapon.type == TESObjectWEAP::kWeapType_OneHandThrown) {
        return WeaponClass::thrown;
    }
    return fallout_gamebryo::classify_common_weapon_type(weapon.type);
}

WeaponClass classify_weapon(const TESObjectWEAP* weapon) noexcept {
    if (weapon == nullptr) {
        return WeaponClass::none;
    }
    return classify_weapon(WeaponClassificationFacts{.form_id = weapon->refID,
        .type = static_cast<std::uint32_t>(weapon->eWeaponType),
        .projectiles = weapon->numProjectiles,
        .weapon_skill = static_cast<std::uint32_t>(weapon->weaponSkill)});
}

std::optional<NativeSignal>
read_hit_signal(const ActorHitData& hit, const HitForms& forms, bool incoming) noexcept {
    if (!std::isfinite(hit.healthDmg)) {
        return std::nullopt;
    }
    const bool explosion = (hit.flags & hit_flag_explosion) != 0U;
    const auto reference = hit_identity(hit, forms, explosion);
    const auto flags = static_cast<std::uint32_t>(hit.flags);
    return fallout_gamebryo::make_hit_signal(HitObservation{.forms = forms,
        .reference = reference,
        .incoming = incoming,
        .explosion = explosion,
        .confirmed_damage = hit.healthDmg > 0.0F,
        .critical = (flags & static_cast<std::uint32_t>(ActorHitData::kHitData_IsCritical)) != 0U,
        .sneak_critical = (flags & static_cast<std::uint32_t>(
                                       ActorHitData::kHitData_IsSneakAttackCritical)) != 0U,
        .crippled = (flags & static_cast<std::uint32_t>(ActorHitData::kHitData_CripplePart)) != 0U,
        .target_blocking = (flags & hit_flag_target_is_blocking) != 0U,
        .attacker_present = hit.source != nullptr,
        .weapon_present = hit.weapon != nullptr});
}

std::optional<PlayerReaction> read_player_reaction(const ReactionState& state) noexcept {
    return fallout_gamebryo::decode_player_reaction(state, HighProcess::kAnimAction_Stagger);
}
} // namespace fallout_new_vegas
