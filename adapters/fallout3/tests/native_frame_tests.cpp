#include "../../fallout_gamebryo/tests/loop_fixture.hpp"
#include "ammo_spend.hpp"
#include "event_reducer.hpp"

#include <catch2/catch_test_macros.hpp>
#include <fallout_gamebryo/game_sample.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>
#include <fallout_gamebryo/settings.hpp>

#include <chrono>
#include <cstddef>
#include <optional>
#include <thread>
#include <utility>

namespace {
using namespace fallout_gamebryo;
using namespace fallout_gamebryo::test;
using fallout3_adapter::ammo_spend;
using fallout3_adapter::GameSignal;
using fallout3_adapter::GameSignalKind;
using Fixture = LoopFixture<fallout3_adapter::SignalTranslator>;

TEST_CASE_METHOD(Fixture,
    "Dry fire reads equipment only for a live game-thread frame",
    "[fallout3][loop]") {
    std::size_t reads{};
    const auto read_equipment = [&] noexcept {
        ++reads;
        return std::pair{player, rifle};
    };
    loop.dry_fire(read_equipment);
    start();
    std::thread other([&] { loop.dry_fire(read_equipment); });
    other.join();
    CHECK(reads == 0U);
    loop.dry_fire(read_equipment);
    loop.dry_fire([] noexcept { return std::pair{player, rifle + 1U}; });
    loop.run_frame(gameplay);
    REQUIRE(worker.events.size() == 1U);
    CHECK(worker.events.front().kind == EventKind::dry_fire);
    loop.request_invalidation();
    loop.dry_fire(read_equipment);
    CHECK(reads == 1U);
}

TEST_CASE_METHOD(Fixture,
    "Only the active game thread can sample and queue callbacks",
    "[fallout3][loop]") {
    loop.run_frame(gameplay);
    CHECK(worker.frames == 0U);
    CHECK_FALSE(loop.accepting_events());
    loop.activate(worker, Settings{});
    CHECK_FALSE(loop.accepting_events());
    loop.enqueue(dry_fire);
    loop.run_frame(gameplay);
    CHECK(worker.events.empty());
    REQUIRE(loop.accepting_events());

    bool accepted = true;
    std::thread other([&] {
        accepted = loop.accepting_events();
        loop.run_frame(gameplay);
        loop.enqueue(dry_fire);
    });
    other.join();
    CHECK_FALSE(accepted);
    CHECK(worker.frames == 1U);
    loop.enqueue(dry_fire);
    loop.run_frame(gameplay);
    REQUIRE(worker.events.size() == 1U);
    CHECK(worker.events.front().frame == 1U);
    CHECK(worker.events.front().kind == EventKind::dry_fire);
    CHECK(worker.latest.frame == 2U);
    loop.run_frame(gameplay);
    CHECK(worker.events.empty());

    loop.request_stop();
    loop.request_stop();
    loop.run_frame(gameplay);
    CHECK_FALSE(loop.accepting_events());
    CHECK(worker.stops == 1U);
    CHECK(worker.frames == 3U);
}

TEST_CASE_METHOD(Fixture,
    "A stop received during startup cannot be undone by activation",
    "[fallout3][loop]") {
    loop.request_stop();
    loop.activate(worker, Settings{});
    loop.run_frame(gameplay);
    CHECK_FALSE(loop.active());
    CHECK(worker.stops == 1U);
    CHECK(worker.frames == 0U);
}

TEST_CASE_METHOD(Fixture,
    "Changing world drops queued callbacks and the previous observation",
    "[fallout3][loop]") {
    start();
    loop.enqueue(dry_fire);
    loop.request_invalidation();
    loop.request_invalidation();
    CHECK_FALSE(loop.accepting_events());
    loop.enqueue(dry_fire);
    bool stale = true;
    loop.run_frame(gameplay,
        [&](const Observation&, const std::optional<Observation>& previous, bool) {
            stale = previous.has_value();
        });
    CHECK_FALSE(stale);
    CHECK(worker.invalidations == 1U);
    CHECK(worker.latest.epoch == 2U);
    CHECK(worker.events.empty());
    loop.enqueue(dry_fire);
    loop.run_frame(gameplay);
    REQUIRE(worker.events.size() == 1U);
    CHECK(worker.events.front().epoch == 2U);
    CHECK(worker.events.front().action == 1U);
}

TEST_CASE_METHOD(Fixture,
    "World reset clears both VATS and animation history",
    "[fallout3][loop]") {
    start();
    SECTION("playback cannot accept a selection from the previous world") {
        loop.run_frame([](ObservationFacts facts) {
            auto sample = gameplay(facts);
            sample.observation.mode = Mode::vats_selection;
            sample.vats_selection = VatsSelection::limb;
            return sample;
        });
        REQUIRE(worker.events.size() == 1U);
        CHECK(worker.events.front().kind == EventKind::vats_select);
        loop.request_invalidation();
        loop.run_frame([](ObservationFacts facts) {
            auto sample = gameplay(facts);
            sample.observation.mode = Mode::vats_playback;
            return sample;
        });
        CHECK(worker.events.empty());
    }
    SECTION("a new throw can start on the first frame of a new world") {
        const auto release = [](ObservationFacts facts) {
            auto sample = gameplay(facts);
            sample.observation.weapon.kind = WeaponClass::thrown;
            sample.animation = PlayerAnimation::throw_release;
            return sample;
        };
        loop.run_frame(release);
        REQUIRE(worker.events.size() == 1U);
        loop.run_frame(release);
        CHECK(worker.events.empty());
        loop.request_invalidation();
        loop.run_frame(release);
        REQUIRE(worker.events.size() == 1U);
        CHECK(worker.events.front().kind == EventKind::thrown);
        CHECK(worker.events.front().epoch == 2U);
    }
}

TEST_CASE_METHOD(Fixture,
    "A world change during sampling drops the in-flight frame",
    "[fallout3][loop]") {
    start();
    loop.run_frame([&](ObservationFacts facts) {
        loop.request_invalidation();
        return gameplay(facts);
    });
    CHECK(worker.frames == 1U);
    loop.run_frame(gameplay);
    CHECK(worker.invalidations == 1U);
    CHECK(worker.latest.epoch == 2U);
}

TEST_CASE_METHOD(Fixture,
    "Overflow never publishes the old frame or partial batch",
    "[fallout3][loop]") {
    start();
    for (std::size_t i = 0; i < event_capacity; ++i) {
        loop.enqueue(dry_fire);
    }
    REQUIRE(worker.invalidations == 0U);
    SECTION("in the game sampler") {
        loop.run_frame([&](ObservationFacts facts) {
            loop.enqueue(dry_fire);
            return gameplay(facts);
        });
    }
    SECTION("in an adapter observation callback") {
        loop.run_frame(gameplay, [&](const Observation&, const std::optional<Observation>&, bool) {
            loop.enqueue(dry_fire);
        });
    }
    SECTION("in an automatically generated action") {
        loop.run_frame([](ObservationFacts facts) {
            auto sample = gameplay(facts);
            sample.observation.mode = Mode::vats_selection;
            sample.vats_selection = VatsSelection::target;
            return sample;
        });
    }
    CHECK(worker.invalidations == 1U);
    CHECK(worker.frames == 1U);
    CHECK_FALSE(loop.capture().last());
    loop.run_frame(gameplay);
    CHECK(worker.frames == 2U);
    CHECK(worker.latest.epoch == 2U);
    CHECK(worker.events.empty());
}

TEST_CASE_METHOD(Fixture,
    "An attack and a magazine decrease confirm one shot on the upcoming frame",
    "[fallout3][loop]") {
    start();
    const auto fired = std::chrono::steady_clock::now();
    loop.enqueue(GameSignal{.kind = GameSignalKind::fire_weapon,
                     .source = player,
                     .form = rifle,
                     .weapon_class = WeaponClass::rifle,
                     .has_ammo_tracking = true},
        fired,
        loop.capture().frame() + 1U);
    loop.run_frame(
        [](ObservationFacts facts) {
            auto sample = gameplay(facts);
            sample.observation.weapon.loaded_ammo = 4U;
            return sample;
        },
        [&](const Observation& current,
            const std::optional<Observation>& previous,
            bool interrupted) {
            if (!interrupted) {
                if (const auto spent = ammo_spend(current, previous)) {
                    loop.enqueue(spent->signal, current.at);
                }
            }
        });
    REQUIRE(worker.events.size() == 1U);
    const auto& shot = worker.events.front();
    CHECK(shot.kind == EventKind::shot);
    CHECK(shot.at == fired);
    CHECK(shot.frame == 2U);
    CHECK(shot.epoch == worker.latest.epoch);
    CHECK(shot.weapon == rifle);
}

TEST_CASE("Ammo spend requires a decrease on the same drawn firearm", "[fallout3][loop]") {
    auto previous = gameplay({}).observation;
    auto current = previous;
    CHECK_FALSE(ammo_spend(current, previous));
    current.weapon.loaded_ammo = 6U;
    CHECK_FALSE(ammo_spend(current, previous));
    current.weapon.loaded_ammo = 0U;
    REQUIRE(ammo_spend(current, previous));
    CHECK_FALSE(ammo_spend(current, std::nullopt));
    SECTION("swapped weapon") {
        current.weapon.id++;
    }
    SECTION("holstered") {
        current.weapon.drawn = false;
    }
    SECTION("just drawn") {
        previous.weapon.drawn = false;
    }
    SECTION("unknown old count") {
        previous.weapon.loaded_ammo.reset();
    }
    SECTION("unknown new count") {
        current.weapon.loaded_ammo.reset();
    }
    SECTION("not a firearm") {
        current.weapon.kind = WeaponClass::melee;
    }
    CHECK_FALSE(ammo_spend(current, previous));
}
} // namespace
