#include <fallout_gamebryo/capture.hpp>
#include <fallout_gamebryo/game_sample.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>
#include <fallout_gamebryo/signals.hpp>
#include <inputnext_adapters/body_program.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <optional>
#include <stdexcept>

namespace {
using namespace std::chrono_literals;
using fallout_gamebryo::ActionTracker;
using fallout_gamebryo::Event;
using fallout_gamebryo::EventKind;
using fallout_gamebryo::FrameCapture;
using fallout_gamebryo::Menu;
using fallout_gamebryo::Mode;
using fallout_gamebryo::MonoTime;
using fallout_gamebryo::NativeSignal;
using fallout_gamebryo::NativeSignalKind;
using fallout_gamebryo::Observation;
using fallout_gamebryo::PlayerAnimation;
using fallout_gamebryo::SignalReducer;
using fallout_gamebryo::TriggerSide;
using fallout_gamebryo::VatsSelection;
using fallout_gamebryo::WeaponClass;

template <typename Value>
Value require_value(const std::optional<Value>& value) {
    if (!value) {
        throw std::runtime_error{"Expected a captured action"};
    }
    return *value;
}

Observation next_frame(FrameCapture& capture, Mode mode) {
    auto facts =
        capture.begin_frame(MonoTime{} + 10ms, TriggerSide::right, TriggerSide::left, true);
    facts.player = 0x14U;
    facts.mode = mode;
    facts.health_current = 70.0F;
    facts.health_maximum = 100.0F;
    return make_observation(facts);
}

TEST_CASE("VATS camera codes and menu visibility determine selection and playback",
    "[fallout-gamebryo][capture]") {
    using fallout_gamebryo::decode_vats;
    const auto target = require_value(decode_vats(1U, true));
    CHECK(target.mode == Mode::vats_selection);
    CHECK(target.menu == Menu::none);
    CHECK(target.selection == VatsSelection::target);
    const auto limb = require_value(decode_vats(2U, true));
    CHECK(limb.mode == Mode::vats_selection);
    CHECK(limb.selection == VatsSelection::limb);
    CHECK_FALSE(decode_vats(1U, false));
    CHECK_FALSE(decode_vats(2U, false));
    CHECK_FALSE(decode_vats(0U, false));
    const auto unknown = require_value(decode_vats(3U, true));
    CHECK(unknown.mode == Mode::menu);
    CHECK(unknown.menu == Menu::other);
    CHECK_FALSE(unknown.selection);
    for (const bool visible : {false, true}) {
        const auto playback = require_value(decode_vats(4U, visible));
        CHECK(playback.mode == Mode::vats_playback);
        CHECK(playback.menu == Menu::none);
        CHECK_FALSE(playback.selection);
    }
}

TEST_CASE("VATS selection changes and playback emit one action per transition",
    "[fallout-gamebryo][capture]") {
    FrameCapture capture;
    ActionTracker actions;
    SignalReducer reducer;
    const auto select = [&](VatsSelection selection) {
        const auto sample = next_frame(capture, Mode::vats_selection);
        REQUIRE(capture.commit(sample));
        return actions.observe(sample, PlayerAnimation::other, selection);
    };
    auto signal = require_value(select(VatsSelection::target));
    CHECK(signal.kind == NativeSignalKind::vats_select);
    CHECK(signal.source == 0x14U);
    REQUIRE(capture.stamp(signal, MonoTime{} + 11ms, capture.frame()));
    const auto selected = require_value(reducer.translate_action(signal));
    CHECK(selected.kind == EventKind::vats_select);
    CHECK_FALSE(select(VatsSelection::target));
    const auto limb = require_value(select(VatsSelection::limb));
    CHECK(limb.kind == NativeSignalKind::vats_select);
    CHECK_FALSE(select(VatsSelection::limb));

    const auto playback = [&] {
        const auto sample = next_frame(capture, Mode::vats_playback);
        REQUIRE(capture.commit(sample));
        return actions.observe(sample, PlayerAnimation::other, std::nullopt);
    };
    SECTION("acceptance keeps the selection context for the policy") {
        auto accept = require_value(playback());
        CHECK(accept.kind == NativeSignalKind::vats_accept);
        REQUIRE(capture.stamp(accept, MonoTime{} + 12ms, capture.frame()));
        const auto event = require_value(reducer.translate_action(accept));
        CHECK(event.kind == EventKind::vats_accept);
        CHECK(event.mode == Mode::vats_selection);
        CHECK(event.action == selected.action + 1U);
        CHECK_FALSE(playback());
    }
    SECTION("leaving selection without accepting clears pending acceptance") {
        CHECK_FALSE(actions.observe(next_frame(capture, Mode::gameplay),
            PlayerAnimation::other,
            std::nullopt));
        CHECK_FALSE(playback());
    }
}

TEST_CASE("Melee and throw animations trigger once and rearm after an idle frame",
    "[fallout-gamebryo][capture]") {
    FrameCapture capture;
    ActionTracker actions;
    const auto animate = [&](WeaponClass weapon, PlayerAnimation animation) {
        auto sample = next_frame(capture, Mode::gameplay);
        sample.weapon.id = 0x123U;
        sample.weapon.kind = weapon;
        return actions.observe(sample, animation, std::nullopt);
    };
    SECTION("a firearm cannot produce a melee swing") {
        CHECK_FALSE(animate(WeaponClass::rifle, PlayerAnimation::melee_attack));
        const auto swing =
            require_value(animate(WeaponClass::melee, PlayerAnimation::melee_attack));
        CHECK(swing.kind == NativeSignalKind::melee_swing);
        CHECK(swing.form == 0x123U);
        CHECK_FALSE(animate(WeaponClass::melee, PlayerAnimation::melee_attack));
        CHECK_FALSE(animate(WeaponClass::unarmed, PlayerAnimation::other));
        CHECK(animate(WeaponClass::unarmed, PlayerAnimation::melee_attack));
    }
    SECTION("a thrown weapon requires a new release") {
        const auto release =
            require_value(animate(WeaponClass::thrown, PlayerAnimation::throw_release));
        CHECK(release.kind == NativeSignalKind::thrown);
        CHECK_FALSE(animate(WeaponClass::thrown, PlayerAnimation::throw_release));
        CHECK_FALSE(animate(WeaponClass::thrown, PlayerAnimation::other));
        CHECK(animate(WeaponClass::thrown, PlayerAnimation::throw_release));
    }
}

TEST_CASE("Frame capture guards focus and preserves explicit menu and attack timing",
    "[fallout-gamebryo][capture]") {
    FrameCapture capture;
    NativeSignal signal{};
    const auto sampled_at = MonoTime{} + 12ms;
    CHECK_FALSE(capture.stamp(signal, sampled_at, 1U));
    auto sample = next_frame(capture, Mode::gameplay);
    CHECK(sample.frame == 1U);
    CHECK(sample.attack_trigger == TriggerSide::right);
    CHECK(sample.aim_trigger == TriggerSide::left);
    SECTION("a dead player") {
        sample.alive = false;
    }
    SECTION("an unfocused player") {
        sample.focused = false;
    }
    SECTION("an active player") {
        REQUIRE(capture.commit(sample));
        REQUIRE(capture.stamp(signal, sampled_at, capture.frame() + 1U));
        CHECK(signal.at == sampled_at);
        CHECK(signal.epoch == sample.epoch);
        CHECK(signal.frame == 2U);
        CHECK(signal.mode == Mode::gameplay);
        NativeSignal menu{.mode = Mode::menu, .menu = Menu::terminal};
        REQUIRE(capture.stamp(menu, sampled_at, capture.frame()));
        CHECK(menu.mode == Mode::menu);
        CHECK(menu.menu == Menu::terminal);
        return;
    }
    REQUIRE(capture.commit(sample));
    CHECK_FALSE(capture.stamp(signal, sampled_at, capture.frame()));
}

TEST_CASE("Dry fire requires the same player and drawn weapon as the latest frame",
    "[fallout-gamebryo][capture]") {
    FrameCapture capture;
    auto sample = next_frame(capture, Mode::gameplay);
    sample.weapon = {.id = 0x422U, .kind = WeaponClass::pistol, .drawn = true};
    CHECK_FALSE(capture.dry_fire(sample.player, sample.weapon.id));
    REQUIRE(capture.commit(sample));
    const auto signal = require_value(capture.dry_fire(sample.player, sample.weapon.id));
    CHECK(signal.kind == NativeSignalKind::dry_fire);
    CHECK(signal.weapon_class == WeaponClass::pistol);
    CHECK_FALSE(capture.dry_fire(sample.player + 1U, sample.weapon.id));
    CHECK_FALSE(capture.dry_fire(sample.player, sample.weapon.id + 1U));
    SECTION("holstered") {
        sample.weapon.drawn = false;
    }
    SECTION("in a menu") {
        sample.mode = Mode::menu;
    }
    SECTION("focus lost") {
        sample.focused = false;
    }
    SECTION("dead") {
        sample.alive = false;
    }
    REQUIRE(capture.commit(sample));
    CHECK_FALSE(capture.dry_fire(sample.player, sample.weapon.id));
}

TEST_CASE("A full event batch rejects overflow without overwriting existing events",
    "[fallout-gamebryo][capture]") {
    fallout_gamebryo::EventBatch batch;
    for (std::size_t i = 0; i < fallout_gamebryo::event_capacity; ++i) {
        REQUIRE(batch.append(Event{.action = i + 1U}));
    }
    CHECK_FALSE(batch.append(Event{}));
    const auto events = batch.events();
    REQUIRE(events.size() == fallout_gamebryo::event_capacity);
    CHECK(events.front().action == 1U);
    CHECK(events.back().action == fallout_gamebryo::event_capacity);
    batch.clear();
    CHECK(batch.events().empty());
    REQUIRE(batch.append(Event{.action = 77U}));
    CHECK(batch.events().front().action == 77U);
}

TEST_CASE("A world reset rejects obsolete samples without restarting the frame clock",
    "[fallout-gamebryo][capture]") {
    FrameCapture capture;
    const auto sample = next_frame(capture, Mode::gameplay);
    REQUIRE(capture.commit(sample));
    capture.invalidate();
    CHECK(capture.epoch() == sample.epoch + 1U);
    CHECK_FALSE(capture.commit(sample));
    CHECK_FALSE(capture.last());
    const auto next = next_frame(capture, Mode::gameplay);
    CHECK(next.frame == sample.frame + 1U);
    CHECK(next.epoch == capture.epoch());
}
} // namespace
