#include "../../fallout_gamebryo/tests/loop_fixture.hpp"
#include "../src/event_reducer.hpp"

#include <catch2/catch_test_macros.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>

#include <memory>

namespace {
using namespace fallout_gamebryo;
using namespace fallout_gamebryo::test;
using fallout_new_vegas::GameSignal;
using fallout_new_vegas::GameSignalKind;

TEST_CASE("ShowOff confirmation survives a normal frame and is cancelled on interruption",
    "[new-vegas][loop]") {
    const auto fixture = std::make_unique<LoopFixture<fallout_new_vegas::SignalTranslator>>();
    fixture->start();
    auto& loop = fixture->loop;
    const auto& worker = fixture->worker;
    loop.enqueue(GameSignal{.kind = GameSignalKind::fire_weapon,
        .source = player,
        .form = rifle,
        .weapon_class = WeaponClass::rifle});
    bool expect_shot = false;
    SECTION("normal gameplay") {
        loop.run_frame(gameplay);
        expect_shot = true;
    }
    SECTION("reloading") {
        loop.run_frame([](ObservationFacts facts) {
            facts.reloading = true;
            return gameplay(facts);
        });
    }
    SECTION("changing world") {
        loop.request_invalidation();
        loop.run_frame(gameplay);
    }
    REQUIRE(worker.events.empty());
    loop.enqueue(GameSignal{.kind = GameSignalKind::projectile_create,
        .source = player,
        .form = rifle,
        .projectile = 0x234U});
    loop.enqueue(dry_fire);
    loop.run_frame(gameplay);
    REQUIRE(worker.events.size() == (expect_shot ? 2U : 1U));
    if (expect_shot) {
        CHECK(worker.events.front().kind == EventKind::shot);
        CHECK(worker.events.front().weapon == rifle);
    }
    CHECK(worker.events.back().kind == EventKind::dry_fire);
    CHECK(worker.events.back().action == worker.events.size());
}
} // namespace
