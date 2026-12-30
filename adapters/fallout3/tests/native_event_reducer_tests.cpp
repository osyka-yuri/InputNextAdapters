#include "event_reducer.hpp"
#include "native_observation.hpp"
#include "runtime_layout.hpp"

#include <catch2/catch_test_macros.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <chrono>
#include <cstdint>
#include <optional>
#include <stdexcept>

namespace {
using namespace std::chrono_literals;
using fallout3_adapter::GameSignal;
using fallout3_adapter::GameSignalKind;
using fallout3_adapter::is_reload_action;
using fallout3_adapter::SignalTranslator;
using fallout_gamebryo::Event;
using fallout_gamebryo::EventKind;
using fallout_gamebryo::Menu;
using fallout_gamebryo::Mode;
using fallout_gamebryo::MonoTime; // NOLINT(misc-include-cleaner)
using fallout_gamebryo::NativeSignal;
using fallout_gamebryo::NativeSignalKind;
using fallout_gamebryo::WeaponClass;

constexpr std::uint32_t player = 0x14U;
constexpr std::uint32_t rifle = 0x14AU;

Event require_event(const std::optional<Event>& event) {
    if (!event) {
        throw std::runtime_error{"Expected a confirmed game event"};
    }
    return *event;
}

Event require_shot(const std::optional<Event>& event) {
    const auto shot = require_event(event);
    if (shot.kind != EventKind::shot) {
        throw std::runtime_error{"Expected a shot event"};
    }
    return shot;
}

TEST_CASE("Attack signals pair with later ammo-spend signals within adjacent frames",
    "[fallout3][signals]") {
    SignalTranslator translator;
    translator.reset(1U);

    const GameSignal fire{.at = MonoTime{} + 10ms,
        .epoch = 1U,
        .frame = 5U,
        .mode = Mode::gameplay,
        .kind = GameSignalKind::fire_weapon,
        .source = player,
        .form = rifle,
        .weapon_class = WeaponClass::rifle,
        .has_ammo_tracking = true};
    const GameSignal ammo{.at = MonoTime{} + 18ms,
        .epoch = 1U,
        .frame = 6U,
        .mode = Mode::gameplay,
        .kind = GameSignalKind::ammo_spent,
        .source = player,
        .form = rifle,
        .weapon_class = WeaponClass::rifle,
        .has_ammo_tracking = true};

    SECTION("same-frame ammo drop confirms the attack") {
        auto same_frame_ammo = ammo;
        same_frame_ammo.frame = fire.frame;
        CHECK_FALSE(translator.translate(fire, player));
        const auto shot = require_shot(translator.translate(same_frame_ammo, player));
        CHECK(shot.at == fire.at);
    }
    SECTION("next-frame ammo drop confirms the attack") {
        CHECK_FALSE(translator.translate(fire, player));
        const auto shot = require_shot(translator.translate(ammo, player));
        CHECK(shot.at == fire.at);
    }
    SECTION("an earlier ammo fallback does not consume a later tracked attack") {
        const auto first_shot = require_shot(translator.translate(ammo, player));
        CHECK(first_shot.at == ammo.at);

        auto later_fire = fire;
        later_fire.at = ammo.at + 2ms;
        later_fire.frame = ammo.frame;
        CHECK_FALSE(translator.translate(later_fire, player));

        auto later_ammo = ammo;
        later_ammo.at = later_fire.at + 6ms;
        later_ammo.frame = later_fire.frame + 1U;
        const auto second_shot = require_shot(translator.translate(later_ammo, player));
        CHECK(second_shot.at == later_fire.at);
    }
    SECTION("expired pending attack falls back to the ammo timestamp") {
        CHECK_FALSE(translator.translate(fire, player));
        translator.advance(fire.at + 151ms);
        const auto shot = require_shot(translator.translate(ammo, player));
        CHECK(shot.at == ammo.at);

        // Once expiry is observed, a later timestamp reversal cannot revive the attack.
        translator.reset(1U);
        CHECK_FALSE(translator.translate(fire, player));
        auto expired_ammo = ammo;
        expired_ammo.at = fire.at + 151ms;
        const auto expired_shot = require_shot(translator.translate(expired_ammo, player));
        CHECK(expired_shot.at == expired_ammo.at);

        const auto older_shot = require_shot(translator.translate(ammo, player));
        CHECK(older_shot.at == ammo.at);
    }
    SECTION("cancellation prevents a pending attack from retiming fallback ammo") {
        CHECK_FALSE(translator.translate(fire, player));
        translator.cancel_pending_shots();
        const auto shot = require_shot(translator.translate(ammo, player));
        CHECK(shot.at == ammo.at);
    }

    SECTION("a confirmed attack cannot retime a second ammunition drop") {
        CHECK_FALSE(translator.translate(fire, player));
        CHECK(require_shot(translator.translate(ammo, player)).at == fire.at);
        auto second = ammo;
        second.at += 2ms;
        CHECK(require_shot(translator.translate(second, player)).at == second.at);
    }
    SECTION("a later timestamp cannot pair an earlier frame with an attack") {
        auto earlier = ammo;
        earlier.frame = fire.frame - 1U;
        CHECK_FALSE(translator.translate(fire, player));
        CHECK(require_shot(translator.translate(earlier, player)).at == earlier.at);
    }
    SECTION("ammo from a frame gap cannot confirm the attack") {
        auto late_ammo = ammo;
        late_ammo.frame = fire.frame + 2U;
        CHECK_FALSE(translator.translate(fire, player));
        const auto shot = require_shot(translator.translate(late_ammo, player));
        CHECK(shot.at == late_ammo.at);
    }

    SECTION("ammo for another weapon cannot confirm the attack") {
        auto other_ammo = ammo;
        other_ammo.form = rifle + 1U;
        CHECK_FALSE(translator.translate(fire, player));
        const auto shot = require_shot(translator.translate(other_ammo, player));
        CHECK(shot.at == other_ammo.at);
    }

    SECTION("an untracked attack emits directly and clears a pending tracked attack") {
        CHECK_FALSE(translator.translate(fire, player));

        auto untracked = fire;
        untracked.at += 2ms;
        untracked.has_ammo_tracking = false;
        const auto direct_shot = require_shot(translator.translate(untracked, player));
        CHECK(direct_shot.at == untracked.at);

        const auto fallback_shot = require_shot(translator.translate(ammo, player));
        CHECK(fallback_shot.at == ammo.at);

        const auto repeated_direct_shot = require_shot(translator.translate(untracked, player));
        CHECK(repeated_direct_shot.at == untracked.at);
    }
    SECTION("the inclusive 150ms boundary still pairs") {
        auto boundary = ammo;
        boundary.at = fire.at + 150ms;
        CHECK_FALSE(translator.translate(fire, player));
        translator.advance(boundary.at);
        const auto shot = require_shot(translator.translate(boundary, player));
        CHECK(shot.at == fire.at);
    }

    SECTION("mode mismatch leaves ammo as an independent fallback shot") {
        auto vats_ammo = ammo;
        vats_ammo.mode = Mode::vats_playback;
        CHECK_FALSE(translator.translate(fire, player));
        const auto shot = require_shot(translator.translate(vats_ammo, player));
        CHECK(shot.at == vats_ammo.at);
    }

    SECTION("a backwards clock invalidates a pending attack from the future") {
        CHECK_FALSE(translator.translate(fire, player));
        translator.advance(fire.at - 1ms);
        const auto shot = require_shot(translator.translate(ammo, player));
        CHECK(shot.at == ammo.at);
    }
    SECTION("uninitialized translator rejects epoch zero") {
        SignalTranslator fresh;
        auto epoch_zero = fire;
        epoch_zero.epoch = 0U;
        epoch_zero.has_ammo_tracking = false;
        CHECK_FALSE(fresh.translate(epoch_zero, player));
    }
}

TEST_CASE("Fallout 3 hit translation validates damage, blocks, explosions, and dedup",
    "[fallout3][signals]") {
    constexpr std::uint32_t npc = 0x201U;
    constexpr std::uint32_t second_npc = 0x202U;
    SignalTranslator translator;
    translator.reset(4U);

    NativeSignal hit{.at = MonoTime{} + 10ms,
        .epoch = 4U,
        .frame = 3U,
        .mode = Mode::gameplay,
        .kind = NativeSignalKind::hit_received,
        .source = npc,
        .target = player,
        .hit_reference = 0xAAA1U,
        .weapon_class = WeaponClass::melee,
        .confirmed_damage = true};

    CHECK(require_event(translator.translate(hit, player)).kind == EventKind::hit);
    CHECK_FALSE(translator.translate(hit, player));

    hit.hit_reference = 0xAAA2U;
    hit.confirmed_damage = false;
    hit.hit_outcome = fallout_gamebryo::HitOutcome::blocked;
    CHECK(require_event(translator.translate(hit, player)).kind == EventKind::hit);

    hit.hit_reference = 0xAAA3U;
    hit.explosion_damage = true;
    CHECK_FALSE(translator.translate(hit, player));

    hit.source = player;
    hit.confirmed_damage = true;
    hit.hit_outcome = fallout_gamebryo::HitOutcome::ordinary;
    CHECK(require_event(translator.translate(hit, player)).kind == EventKind::explosion);

    hit.hit_reference = 0xBBB1U;
    hit.target = npc;
    CHECK(require_event(translator.translate(hit, player)).kind == EventKind::explosion_dealt);
    hit.target = second_npc;
    CHECK_FALSE(translator.translate(hit, player));

    hit.hit_reference = 0U;
    hit.target = npc;
    hit.frame = 4U;
    CHECK(require_event(translator.translate(hit, player)).kind == EventKind::hit);

    hit.explosion_damage = false;
    hit.source = npc;
    hit.target = player;
    hit.mode = Mode::vats_selection;
    CHECK(require_event(translator.translate(hit, player)).kind == EventKind::hit);

    // Non-explosion incoming hit with unknown source is dropped before allocating an action ID.
    hit.mode = Mode::gameplay;
    hit.source = 0U;
    hit.hit_reference = 0xCCC1U;
    CHECK_FALSE(translator.translate(hit, player));
    hit.explosion_damage = true;
    CHECK(require_event(translator.translate(hit, player)).kind == EventKind::explosion);

    hit.source = player;
    hit.target = npc;
    hit.hit_reference = 0xDDD1U;
    CHECK(require_event(translator.translate(hit, player)).kind == EventKind::explosion_dealt);
    hit.at += 151ms;
    ++hit.frame;
    CHECK(require_event(translator.translate(hit, player)).kind == EventKind::explosion_dealt);
    hit.hit_reference = 0xDDD2U;
    CHECK(require_event(translator.translate(hit, player)).kind == EventKind::explosion_dealt);

    hit.explosion_damage = false;
    hit.mode = Mode::vats_selection;
    hit.source = player;
    hit.target = npc;
    CHECK_FALSE(translator.translate(hit, player));
}

TEST_CASE("Fallout 3 action translation enforces epoch, player, mode, and menu guards",
    "[fallout3][signals]") {
    SignalTranslator translator;
    translator.reset(5U);

    NativeSignal signal{.at = MonoTime{} + 10ms,
        .epoch = 5U,
        .frame = 1U,
        .mode = Mode::gameplay,
        .kind = NativeSignalKind::dry_fire,
        .source = player,
        .form = rifle,
        .weapon_class = WeaponClass::rifle};

    CHECK_FALSE(translator.translate(signal, 0U));
    auto wrong_epoch = signal;
    wrong_epoch.epoch = 6U;
    CHECK_FALSE(translator.translate(wrong_epoch, player));
    CHECK(require_event(translator.translate(signal, player)).kind == EventKind::dry_fire);

    signal.kind = NativeSignalKind::melee_swing;
    signal.weapon_class = WeaponClass::melee;
    CHECK(require_event(translator.translate(signal, player)).kind == EventKind::melee_swing);

    signal.kind = NativeSignalKind::thrown;
    signal.weapon_class = WeaponClass::thrown;
    CHECK(require_event(translator.translate(signal, player)).kind == EventKind::thrown);

    signal.mode = Mode::vats_selection;
    signal.kind = NativeSignalKind::vats_select;
    CHECK(require_event(translator.translate(signal, player)).kind == EventKind::vats_select);

    signal.mode = Mode::vats_playback;
    signal.kind = NativeSignalKind::vats_accept;
    const auto accept = require_event(translator.translate(signal, player));
    CHECK(accept.kind == EventKind::vats_accept);
    CHECK(accept.mode == Mode::vats_selection);

    auto equip = signal;
    equip.mode = Mode::menu;
    equip.menu = Menu::container;
    equip.kind = NativeSignalKind::item_equipped;
    CHECK_FALSE(translator.translate(equip, player));

    GameSignal stat{.at = signal.at,
        .epoch = signal.epoch,
        .frame = signal.frame,
        .mode = Mode::menu,
        .menu = Menu::lockpick,
        .kind = GameSignalKind::misc_stat_change,
        .source = player,
        .detail = 4U,
        .delta = 2};
    CHECK_FALSE(translator.translate(stat, player));
    stat.delta = 0;
    CHECK_FALSE(translator.translate(stat, player));
    stat.menu = Menu::container;
    stat.detail = 6U;
    stat.delta = 1;
    CHECK_FALSE(translator.translate(stat, player));
}

TEST_CASE("Fallout 3 MiscStats map quests, locations, locks, terminals, and all four aid items",
    "[fallout3][signals]") {
    SignalTranslator translator;
    translator.reset(2U);

    GameSignal stat{.at = MonoTime{} + 10ms,
        .epoch = 2U,
        .frame = 1U,
        .mode = Mode::gameplay,
        .menu = Menu::none,
        .kind = GameSignalKind::misc_stat_change,
        .source = player,
        .delta = 1};

    stat.detail = 0U;
    CHECK(require_event(translator.translate(stat, player)).kind == EventKind::progress);

    stat.detail = 1U;
    CHECK(require_event(translator.translate(stat, player)).kind == EventKind::progress);

    stat.mode = Mode::menu;
    stat.menu = Menu::lockpick;
    stat.detail = 4U;
    CHECK(require_event(translator.translate(stat, player)).kind == EventKind::pick_lock);

    stat.menu = Menu::terminal;
    stat.detail = 5U;
    CHECK(require_event(translator.translate(stat, player)).kind == EventKind::terminal_success);

    stat.menu = Menu::inventory;
    for (const auto aid_id : {6U, 7U, 8U, 9U}) {
        stat.detail = aid_id;
        CHECK(require_event(translator.translate(stat, player)).kind == EventKind::aid);
    }
}

TEST_CASE("Common and Fallout 3 signals share event action sequencing", "[fallout3][signals]") {
    SignalTranslator translator;
    translator.reset(7U);

    const NativeSignal dry_fire{.at = MonoTime{} + 1ms,
        .epoch = 7U,
        .frame = 1U,
        .mode = Mode::gameplay,
        .kind = NativeSignalKind::dry_fire,
        .source = player,
        .form = rifle,
        .weapon_class = WeaponClass::rifle};
    const auto first = require_event(translator.translate(dry_fire, player));

    const GameSignal progress{.at = MonoTime{} + 2ms,
        .epoch = 7U,
        .frame = 2U,
        .mode = Mode::gameplay,
        .kind = GameSignalKind::misc_stat_change,
        .source = player,
        .detail = 0U,
        .delta = 1};
    const auto second = require_event(translator.translate(progress, player));

    auto vats = dry_fire;
    vats.at += 1ms;
    vats.frame = 3U;
    vats.mode = Mode::vats_selection;
    vats.kind = NativeSignalKind::vats_select;
    const auto third = require_event(translator.translate(vats, player));

    CHECK(second.action == first.action + 1U);
    CHECK(third.action == second.action + 1U);
}

TEST_CASE("Fallout 3 menu hooks require matching menu context", "[fallout3][signals]") {
    SignalTranslator translator;
    translator.reset(3U);

    GameSignal repair{.at = MonoTime{} + 10ms,
        .epoch = 3U,
        .frame = 1U,
        .mode = Mode::menu,
        .menu = Menu::repair,
        .kind = GameSignalKind::repair_item,
        .source = player,
        .target = player};
    CHECK(require_event(translator.translate(repair, player)).kind == EventKind::repair);
    repair.menu = Menu::lockpick;
    CHECK_FALSE(translator.translate(repair, player));

    NativeSignal signal{.at = MonoTime{} + 10ms,
        .epoch = 3U,
        .frame = 1U,
        .mode = Mode::menu,
        .menu = Menu::lockpick,
        .kind = NativeSignalKind::lockpick_broken,
        .source = player,
        .target = player};
    CHECK(require_event(translator.translate(signal, player)).kind == EventKind::break_lockpick);

    signal.menu = Menu::terminal;
    signal.kind = NativeSignalKind::terminal_hack_failed;
    CHECK(require_event(translator.translate(signal, player)).kind == EventKind::terminal_failure);

    signal.menu = Menu::inventory;
    signal.kind = NativeSignalKind::item_equipped;
    signal.form = rifle;
    CHECK(require_event(translator.translate(signal, player)).kind == EventKind::equip);
}

TEST_CASE("Fallout 3 recognizes only its own reload action", "[fallout3][observation]") {
    CHECK(is_reload_action(9));
    CHECK_FALSE(is_reload_action(8));
    CHECK_FALSE(is_reload_action(10));
    CHECK_FALSE(is_reload_action(15));
    CHECK_FALSE(is_reload_action(16));
    CHECK_FALSE(is_reload_action(17));
}

TEST_CASE("Fallout 3 equip filter accepts gear and skips consumables", "[fallout3][signals]") {
    CHECK(fallout3_adapter::is_equippable_gear(fallout3_adapter::form_type::armor));
    CHECK(fallout3_adapter::is_equippable_gear(fallout3_adapter::form_type::weapon));
    CHECK(fallout3_adapter::is_equippable_gear(fallout3_adapter::form_type::ammo));
    CHECK_FALSE(fallout3_adapter::is_equippable_gear(fallout3_adapter::form_type::alchemy));
    CHECK_FALSE(fallout3_adapter::is_equippable_gear(0x19U)); // BOOK
    CHECK_FALSE(fallout3_adapter::is_equippable_gear(0x1DU)); // INGR
}
} // namespace
