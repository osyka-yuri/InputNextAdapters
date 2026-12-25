#include <fallout_gamebryo/combat.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <utility>

namespace {
using fallout_gamebryo::HitForms;
using fallout_gamebryo::HitObservation;
using fallout_gamebryo::HitOutcome;
using fallout_gamebryo::NativeSignalKind;
using fallout_gamebryo::PlayerReaction;
using fallout_gamebryo::ReactionState;
using fallout_gamebryo::WeaponClass;

TEST_CASE("Shared Gamebryo weapon type mappings cover only common SDK codes",
    "[fallout-gamebryo][combat]") {
    // Use the raw x86 values so that swapped SDK constants cannot mask a regression.
    constexpr std::array weapon_types{
        std::pair{0U, WeaponClass::unarmed},
        std::pair{1U, WeaponClass::melee},
        std::pair{2U, WeaponClass::melee},
        std::pair{3U, WeaponClass::pistol},
        std::pair{4U, WeaponClass::energy},
        std::pair{5U, WeaponClass::rifle},
        std::pair{6U, WeaponClass::rifle},
        std::pair{7U, WeaponClass::energy},
        std::pair{8U, WeaponClass::generic_firearm}, // Handle varies by game
        std::pair{9U, WeaponClass::launcher},
        std::pair{10U, WeaponClass::thrown},
        std::pair{11U, WeaponClass::thrown},
        std::pair{12U, WeaponClass::thrown},
        std::pair{13U, WeaponClass::generic_firearm}, // Thrown in New Vegas only
        std::pair{99U, WeaponClass::generic_firearm},
    };
    for (const auto& [type, expected] : weapon_types) {
        CAPTURE(type);
        CHECK(fallout_gamebryo::classify_common_weapon_type(type) == expected);
    }
}

TEST_CASE("Stock Fists actor identities normalize only for direct contact hits",
    "[fallout-gamebryo][combat]") {
    constexpr HitForms fists{.weapon = 0x000001F4U, .weapon_class = WeaponClass::unarmed};
    constexpr std::uintptr_t actor = 0x1200U;
    CHECK(fallout_gamebryo::normalize_fists_hit_reference(fists, actor, actor, false) == 0U);
    CHECK(fallout_gamebryo::normalize_fists_hit_reference(fists, actor, actor, true) == actor);
    CHECK(fallout_gamebryo::normalize_fists_hit_reference(fists, 0x1300U, actor, false) == 0x1300U);

    constexpr HitForms other_weapon{.weapon = 0x000001F5U, .weapon_class = WeaponClass::unarmed};
    constexpr HitForms wrong_class{.weapon = 0x000001F4U, .weapon_class = WeaponClass::melee};
    CHECK(fallout_gamebryo::normalize_fists_hit_reference(other_weapon, actor, actor, false) ==
          actor);
    CHECK(
        fallout_gamebryo::normalize_fists_hit_reference(wrong_class, actor, actor, false) == actor);
}

TEST_CASE("Gamebryo hit decoding produces the common signal contract",
    "[fallout-gamebryo][combat]") {
    constexpr HitForms incoming_melee{.source = 0x20U,
        .target = 0x14U,
        .weapon = 0x42U,
        .weapon_class = WeaponClass::melee};

    SECTION("critical and sneak critical prefer the more specific outcome") {
        const auto critical = fallout_gamebryo::make_hit_signal(
            HitObservation{.forms = {.source = 0x14U,
                               .target = 0x20U,
                               .weapon = 0x42U,
                               .weapon_class = WeaponClass::rifle},
                .incoming = false,
                .confirmed_damage = true,
                .critical = true});
        CHECK(critical.kind == NativeSignalKind::hit_received);
        CHECK(critical.hit_outcome == HitOutcome::critical);
        CHECK(critical.source == 0x14U);
        CHECK(critical.target == 0x20U);
        CHECK(critical.form == 0x42U);
        CHECK(critical.confirmed_damage);

        auto sneak = HitObservation{.forms = {.source = 0x14U,
                                        .target = 0x20U,
                                        .weapon = 0x42U,
                                        .weapon_class = WeaponClass::rifle},
            .critical = true,
            .sneak_critical = true};
        CHECK(fallout_gamebryo::make_hit_signal(sneak).hit_outcome == HitOutcome::sneak_critical);
        sneak.critical = false;
        CHECK(fallout_gamebryo::make_hit_signal(sneak).hit_outcome == HitOutcome::sneak_critical);
    }

    SECTION("crippling precedes block classification") {
        const auto signal =
            fallout_gamebryo::make_hit_signal(HitObservation{.forms = incoming_melee,
                .incoming = true,
                .crippled = true,
                .target_blocking = true,
                .attacker_present = true,
                .weapon_present = true});
        CHECK(signal.hit_outcome == HitOutcome::crippled);
        CHECK(signal.form == 0U);
    }

    SECTION("hit payload fields preserve direction, identity, and damage facts") {
        const auto outgoing = fallout_gamebryo::make_hit_signal(
            HitObservation{.forms = {.source = 0x14U,
                               .target = 0x20U,
                               .weapon = 0x42U,
                               .weapon_class = WeaponClass::rifle},
                .reference = 0x900U,
                .explosion = true,
                .confirmed_damage = true});
        CHECK(outgoing.source == 0x14U);
        CHECK(outgoing.target == 0x20U);
        CHECK(outgoing.form == 0x42U);
        CHECK(outgoing.hit_reference == 0x900U);
        CHECK(outgoing.confirmed_damage);
        CHECK(outgoing.explosion_damage);

        const auto incoming =
            fallout_gamebryo::make_hit_signal(HitObservation{.forms = incoming_melee,
                .reference = 0x901U,
                .incoming = true,
                .confirmed_damage = true});
        CHECK(incoming.source == incoming_melee.source);
        CHECK(incoming.target == incoming_melee.target);
        CHECK(incoming.form == 0U);
        CHECK(incoming.hit_reference == 0x901U);
        CHECK(incoming.confirmed_damage);
        CHECK_FALSE(incoming.explosion_damage);
    }

    SECTION("blocked feedback requires verified melee contact and actor identity") {
        const auto blocked =
            fallout_gamebryo::make_hit_signal(HitObservation{.forms = incoming_melee,
                .incoming = true,
                .target_blocking = true,
                .attacker_present = true,
                .weapon_present = true});
        CHECK(blocked.hit_outcome == HitOutcome::blocked);

        for (const auto variation : {HitObservation{.forms = incoming_melee,
                                         .incoming = true,
                                         .target_blocking = true,
                                         .attacker_present = true,
                                         .weapon_present = false},
                 HitObservation{.forms = incoming_melee,
                     .incoming = true,
                     .target_blocking = true,
                     .attacker_present = false,
                     .weapon_present = true},
                 HitObservation{.forms = incoming_melee,
                     .reference = 0x500U,
                     .incoming = true,
                     .target_blocking = true,
                     .attacker_present = true,
                     .weapon_present = true},
                 HitObservation{.forms = {.source = 0x20U,
                                    .target = 0x14U,
                                    .weapon = 0x42U,
                                    .weapon_class = WeaponClass::rifle},
                     .incoming = true,
                     .target_blocking = true,
                     .attacker_present = true,
                     .weapon_present = true},
                 HitObservation{.forms = {.source = 0x14U,
                                    .target = 0x14U,
                                    .weapon = 0x42U,
                                    .weapon_class = WeaponClass::melee},
                     .incoming = true,
                     .target_blocking = true,
                     .attacker_present = true,
                     .weapon_present = true},
                 HitObservation{.forms = incoming_melee,
                     .incoming = true,
                     .explosion = true,
                     .target_blocking = true,
                     .attacker_present = true,
                     .weapon_present = true}}) {
            CHECK(fallout_gamebryo::make_hit_signal(variation).hit_outcome == HitOutcome::ordinary);
        }

        const auto unarmed = fallout_gamebryo::make_hit_signal(
            HitObservation{.forms = {.source = 0x20U,
                               .target = 0x14U,
                               .weapon = 0x000001F4U,
                               .weapon_class = WeaponClass::unarmed},
                .incoming = true,
                .target_blocking = true,
                .attacker_present = true,
                .weapon_present = true});
        CHECK(unarmed.hit_outcome == HitOutcome::blocked);

        const auto no_source_form = fallout_gamebryo::make_hit_signal(HitObservation{
            .forms = {.target = 0x14U, .weapon = 0x42U, .weapon_class = WeaponClass::melee},
            .incoming = true,
            .target_blocking = true,
            .attacker_present = true,
            .weapon_present = true});
        CHECK(no_source_form.hit_outcome == HitOutcome::ordinary);

        const auto no_weapon_form = fallout_gamebryo::make_hit_signal(HitObservation{
            .forms = {.source = 0x20U, .target = 0x14U, .weapon_class = WeaponClass::melee},
            .incoming = true,
            .target_blocking = true,
            .attacker_present = true,
            .weapon_present = true});
        CHECK(no_weapon_form.hit_outcome == HitOutcome::ordinary);
    }

    SECTION("reaction values keep stagger separate from knockdown") {
        CHECK(fallout_gamebryo::decode_player_reaction(ReactionState{.animation_action = 7}, 7) ==
              PlayerReaction::staggered);
        CHECK(fallout_gamebryo::decode_player_reaction(ReactionState{.animation_action = 8}, 7) ==
              PlayerReaction::steady);
        for (const auto state : std::array<std::uint8_t, 3>{1U, 2U, 3U}) {
            CHECK(fallout_gamebryo::decode_player_reaction(
                      ReactionState{.knocked_state = state, .animation_action = 7},
                      7) == PlayerReaction::knocked_down);
        }
        CHECK_FALSE(
            fallout_gamebryo::decode_player_reaction(ReactionState{.knocked_state = 4U}, 7));
        CHECK_FALSE(
            fallout_gamebryo::decode_player_reaction(ReactionState{.knocked_state = 255U}, 7));
    }
}
} // namespace
