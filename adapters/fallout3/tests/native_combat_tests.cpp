#include "native_combat.hpp"
#include "runtime_layout.hpp"

#include <catch2/catch_test_macros.hpp>
#include <fallout_gamebryo/combat.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace {
namespace weapon_type = fallout_gamebryo::weapon_type_code;
using fallout3_adapter::Actor;
using fallout3_adapter::ActorHitData;
using fallout3_adapter::classify_weapon;
using fallout3_adapter::read_hit_signal;
using fallout3_adapter::read_player_reaction;
using fallout3_adapter::TESObjectWEAP;
using fallout_gamebryo::HitForms;
using fallout_gamebryo::HitOutcome;
using fallout_gamebryo::NativeSignal;
using fallout_gamebryo::PlayerReaction;
using fallout_gamebryo::WeaponClass;

constexpr std::uint32_t player = 0x14U;
constexpr std::uint32_t npc = 0x201U;

struct HitFixture {
    std::max_align_t attacker{};
    std::max_align_t weapon{};
    std::max_align_t contact{};
    ActorHitData hit{};

    HitFixture() noexcept {
        hit.source = reinterpret_cast<Actor*>(&attacker);
        hit.health_dmg = 12.0F;
        hit.weapon = reinterpret_cast<TESObjectWEAP*>(&weapon);
    }
};

[[nodiscard]] NativeSignal require_hit(const ActorHitData& hit,
    const HitForms& forms,
    bool incoming,
    bool force_explosion = false) {
    const auto signal = read_hit_signal(hit, forms, incoming, force_explosion);
    if (!signal) {
        throw std::runtime_error{"Expected a native hit sample"};
    }
    return *signal;
}

TEST_CASE("Fallout 3 weapon classification maps type-8 heavy weapons and multi-pellet guns",
    "[fallout3][native-combat]") {
    TESObjectWEAP weapon{};
    CHECK(classify_weapon(nullptr) == WeaponClass::none);

    weapon.e_weapon_type = weapon_type::two_hand_handle;
    CHECK(classify_weapon(&weapon) == WeaponClass::heavy);

    weapon.ref_id = 0x0000434BU; // WeapRockItLauncher
    CHECK(classify_weapon(&weapon) == WeaponClass::launcher);

    weapon.ref_id = 0x00004335U;
    weapon.e_weapon_type = weapon_type::two_hand_rifle;
    weapon.weapon_skill = fallout3_adapter::actor_val::small_guns;
    weapon.num_projectiles = 9U;
    CHECK(classify_weapon(&weapon) == WeaponClass::shotgun);

    weapon.num_projectiles = 18U;
    CHECK(classify_weapon(&weapon) == WeaponClass::shotgun);

    weapon.e_weapon_type = weapon_type::two_hand_launcher;
    weapon.weapon_skill = fallout3_adapter::actor_val::big_guns;
    weapon.num_projectiles = 8U; // MIRV
    CHECK(classify_weapon(&weapon) == WeaponClass::launcher);

    // Modded multi-projectile non-firearms sharing small/big guns must not become shotguns.
    weapon.weapon_skill = fallout3_adapter::actor_val::small_guns;
    weapon.num_projectiles = 4U;
    weapon.e_weapon_type = weapon_type::one_hand_melee;
    CHECK(classify_weapon(&weapon) == WeaponClass::melee);
    weapon.e_weapon_type = weapon_type::hand_to_hand_melee;
    CHECK(classify_weapon(&weapon) == WeaponClass::unarmed);
    weapon.e_weapon_type = weapon_type::one_hand_grenade;
    CHECK(classify_weapon(&weapon) == WeaponClass::thrown);
    weapon.weapon_skill = fallout3_adapter::actor_val::big_guns;
    weapon.e_weapon_type = weapon_type::two_hand_handle;
    CHECK(classify_weapon(&weapon) == WeaponClass::shotgun);

    weapon.num_projectiles = 1U;
    weapon.e_weapon_type = weapon_type::one_hand_pistol_energy;
    CHECK(classify_weapon(&weapon) == WeaponClass::energy);

    weapon.e_weapon_type = weapon_type::two_hand_rifle_energy;
    weapon.weapon_skill = fallout3_adapter::actor_val::energy_weapons;
    weapon.num_projectiles = 3U; // Tri-Beam Laser Rifle / Metal Blaster
    CHECK(classify_weapon(&weapon) == WeaponClass::energy);

    weapon.num_projectiles = 1U;
    weapon.e_weapon_type = 13U; // One-hand thrown exists in New Vegas but not Fallout 3.
    CHECK(classify_weapon(&weapon) == WeaponClass::generic_firearm);
    weapon.e_weapon_type = weapon_type::hand_to_hand_melee;
    CHECK(classify_weapon(&weapon) == WeaponClass::unarmed);
    weapon.e_weapon_type = weapon_type::one_hand_melee;
    CHECK(classify_weapon(&weapon) == WeaponClass::melee);
    weapon.e_weapon_type = weapon_type::two_hand_melee;
    CHECK(classify_weapon(&weapon) == WeaponClass::melee);
    weapon.e_weapon_type = weapon_type::one_hand_pistol;
    CHECK(classify_weapon(&weapon) == WeaponClass::pistol);
    weapon.e_weapon_type = weapon_type::two_hand_rifle;
    CHECK(classify_weapon(&weapon) == WeaponClass::rifle);
    weapon.e_weapon_type = weapon_type::two_hand_automatic;
    CHECK(classify_weapon(&weapon) == WeaponClass::rifle);
    weapon.e_weapon_type = weapon_type::one_hand_grenade;
    CHECK(classify_weapon(&weapon) == WeaponClass::thrown);
    weapon.e_weapon_type = weapon_type::one_hand_mine;
    CHECK(classify_weapon(&weapon) == WeaponClass::thrown);
    weapon.e_weapon_type = weapon_type::one_hand_lunchbox_mine;
    CHECK(classify_weapon(&weapon) == WeaponClass::thrown);
    weapon.e_weapon_type = 99U;
    CHECK(classify_weapon(&weapon) == WeaponClass::generic_firearm);
}

TEST_CASE("Fallout 3 hit flags decode criticals, sneak crits, blocks, cripples, and blasts",
    "[fallout3][native-combat]") {
    HitFixture fixture;
    auto& hit = fixture.hit;
    constexpr HitForms outgoing{.source = player,
        .target = npc,
        .weapon = 0x42U,
        .weapon_class = WeaponClass::rifle};
    constexpr HitForms incoming_melee{.source = npc,
        .target = player,
        .weapon = 0x42U,
        .weapon_class = WeaponClass::melee};

    CHECK(require_hit(hit, outgoing, false).hit_outcome == HitOutcome::ordinary);
    hit.flags = fallout3_adapter::hit_flags::is_critical;
    CHECK(require_hit(hit, outgoing, false).hit_outcome == HitOutcome::critical);
    hit.flags |= fallout3_adapter::hit_flags::is_sneak_attack_critical;
    CHECK(require_hit(hit, outgoing, false).hit_outcome == HitOutcome::sneak_critical);

    hit.flags = fallout3_adapter::hit_flags::target_is_blocking;
    hit.health_dmg = 0.0F;
    CHECK(require_hit(hit, incoming_melee, true).hit_outcome == HitOutcome::blocked);
    constexpr HitForms incoming_ranged{.source = npc,
        .target = player,
        .weapon = 0x42U,
        .weapon_class = WeaponClass::rifle};
    CHECK(require_hit(hit, incoming_ranged, true).hit_outcome == HitOutcome::ordinary);
    CHECK(require_hit(hit, incoming_melee, true, true).hit_outcome == HitOutcome::ordinary);
    constexpr HitForms self_melee{.source = player,
        .target = player,
        .weapon = 0x42U,
        .weapon_class = WeaponClass::melee};
    CHECK(require_hit(hit, self_melee, true).hit_outcome == HitOutcome::ordinary);
    hit.weapon = nullptr;
    CHECK(require_hit(hit, incoming_melee, true).hit_outcome == HitOutcome::ordinary);
    hit.weapon = reinterpret_cast<TESObjectWEAP*>(&fixture.weapon);

    // Stock Fists can store the attacker pointer in hit.projectile; normalize it to 0.
    constexpr HitForms incoming_fists{.source = npc,
        .target = player,
        .weapon = 0x000001F4U,
        .weapon_class = WeaponClass::unarmed};
    hit.projectile = hit.source;
    const auto fists = require_hit(hit, incoming_fists, true);
    CHECK(fists.hit_reference == 0U);
    CHECK(fists.hit_outcome == HitOutcome::blocked);
    hit.projectile = nullptr;

    hit.health_dmg = 10.0F;
    hit.flags = 0x0010U; // Fatal hits carry 0x0010; must not trigger false cripple cues.
    CHECK(require_hit(hit, incoming_melee, true).hit_outcome == HitOutcome::ordinary);

    hit.flags = fallout3_adapter::hit_flags::cripple_part_mask;
    CHECK(require_hit(hit, incoming_melee, true).hit_outcome == HitOutcome::crippled);
    CHECK(require_hit(hit, outgoing, false).hit_outcome == HitOutcome::ordinary);
    hit.flags |= fallout3_adapter::hit_flags::target_is_blocking;
    CHECK(require_hit(hit, incoming_melee, true).hit_outcome == HitOutcome::crippled);

    hit.flags = fallout3_adapter::hit_flags::target_is_blocking;
    hit.health_dmg = 0.0F;
    hit.projectile = &fixture.contact;
    CHECK(require_hit(hit, incoming_melee, true).hit_outcome == HitOutcome::ordinary);
    hit.projectile = hit.source;
    CHECK(require_hit(hit, incoming_fists, true, true).hit_outcome == HitOutcome::ordinary);
    hit.projectile = nullptr;
    hit.source = nullptr;
    CHECK(require_hit(hit, incoming_melee, true).hit_outcome == HitOutcome::ordinary);
    hit.source = reinterpret_cast<Actor*>(&fixture.attacker);
    constexpr HitForms zero_source{.source = 0U,
        .target = player,
        .weapon = 0x42U,
        .weapon_class = WeaponClass::melee};
    CHECK(require_hit(hit, zero_source, true).hit_outcome == HitOutcome::ordinary);
    hit.health_dmg = 10.0F;

    hit.flags = 0x0800U; // Not an explosion marker in Fallout3.exe 1.7.0.3.
    CHECK_FALSE(require_hit(hit, incoming_melee, true).explosion_damage);

    hit.flags = 0U;
    hit.projectile = &fixture.contact;
    const auto blast = require_hit(hit, outgoing, false, true);
    CHECK(blast.explosion_damage);
    CHECK(blast.hit_reference != 0U);

    hit.health_dmg = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE(read_hit_signal(hit, incoming_melee, true));
    hit.health_dmg = std::numeric_limits<float>::infinity();
    CHECK_FALSE(read_hit_signal(hit, incoming_melee, true));
    hit.health_dmg = -std::numeric_limits<float>::infinity();
    CHECK_FALSE(read_hit_signal(hit, incoming_melee, true));
    hit.health_dmg = -5.0F;
    CHECK_FALSE(require_hit(hit, incoming_melee, true).confirmed_damage);
}

TEST_CASE("Fallout 3 reaction states decode steady, stagger, knockdown, and invalid values",
    "[fallout3][native-combat]") {
    CHECK(read_player_reaction({.knocked_state = 0U, .animation_action = -1}) ==
          PlayerReaction::steady);
    CHECK(read_player_reaction(
              {.knocked_state = 0U, .animation_action = fallout3_adapter::anim_action::stagger}) ==
          PlayerReaction::staggered);
    for (const auto state : std::array<std::uint8_t, 3>{1U, 2U, 3U}) {
        CHECK(read_player_reaction({.knocked_state = state, .animation_action = 0}) ==
              PlayerReaction::knocked_down);
        CHECK(read_player_reaction({.knocked_state = state,
                  .animation_action = fallout3_adapter::anim_action::stagger}) ==
              PlayerReaction::knocked_down);
    }
    CHECK_FALSE(read_player_reaction({.knocked_state = 4U, .animation_action = 0}));
    CHECK_FALSE(read_player_reaction({.knocked_state = 255U, .animation_action = 0}));
}
} // namespace
