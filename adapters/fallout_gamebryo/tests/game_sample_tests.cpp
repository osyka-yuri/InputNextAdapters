#include <fallout_gamebryo/game_menu.hpp>
#include <fallout_gamebryo/game_sample.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>

namespace {
using namespace fallout_gamebryo;

TEST_CASE("Menu priority keeps startup, VATS and overlapping menus distinct",
    "[fallout-gamebryo][sample]") {
    constexpr MenuEntry repair_services{.id = 0x422U, .menu = Menu::repair};
    constexpr MenuEntry recipe{.id = 0x435U, .menu = Menu::crafting};
    bool fallback_read = false;
    const auto sample =
        [&](std::initializer_list<std::uint32_t> menus, std::uint32_t camera, MenuEntry extra) {
            return observe_mode(
                camera,
                extra,
                [&](std::uint32_t id) noexcept { return std::ranges::contains(menus, id); },
                [&] noexcept {
                    fallback_read = true;
                    return true;
                });
        };
    CHECK(sample({menu_type::start, menu_type::vats}, 4U, recipe).mode == Mode::unavailable);
    CHECK(sample({menu_type::loading}, 4U, repair_services).mode == Mode::unavailable);
    CHECK(sample({menu_type::lockpick}, 4U, recipe).mode == Mode::vats_playback);
    CHECK(sample({menu_type::lockpick, menu_type::vats}, 2U, recipe).selection ==
          VatsSelection::limb);
    CHECK(sample({menu_type::lockpick, menu_type::hacking}, 0U, repair_services).menu ==
          Menu::lockpick);
    CHECK(sample({menu_type::computers, menu_type::repair}, 0U, recipe).menu == Menu::terminal);
    CHECK(sample({menu_type::hacking, menu_type::container}, 0U, recipe).menu == Menu::terminal);
    CHECK(sample({menu_type::repair, recipe.id}, 0U, recipe).menu == Menu::repair);
    CHECK(sample({repair_services.id, menu_type::container}, 0U, repair_services).menu ==
          Menu::repair);
    CHECK(sample({recipe.id, menu_type::container}, 0U, recipe).menu == Menu::crafting);
    CHECK(sample({menu_type::container, menu_type::inventory}, 0U, recipe).menu == Menu::container);
    CHECK(sample({menu_type::inventory}, 0U, recipe).menu == Menu::inventory);
    CHECK_FALSE(fallback_read);
    CHECK(sample({repair_services.id}, 0U, recipe).menu == Menu::other);
    CHECK(fallback_read);
    const auto clear = observe_mode(
        0U,
        repair_services,
        []([[maybe_unused]] std::uint32_t id) noexcept { return false; },
        [] noexcept { return false; });
    CHECK(clear.mode == Mode::gameplay);
    CHECK(clear.menu == Menu::none);
}

TEST_CASE("Radiation readings distinguish zero, saturation and unknown data",
    "[fallout-gamebryo][sample]") {
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    constexpr float infinity = std::numeric_limits<float>::infinity();
    CHECK_FALSE(radiation_fraction(-1.0F));
    CHECK_FALSE(radiation_fraction(infinity));
    CHECK_FALSE(radiation_fraction(nan));
    CHECK(radiation_fraction(0.0F) == 0.0F);
    CHECK(radiation_fraction(250.0F) == 0.25F);
    CHECK(radiation_fraction(1200.0F) == 1.0F);
    CHECK(radiation_sources({0.0F, -1.0F}) == 0U);
    CHECK(radiation_sources({0.0F, 3.0F}) == 1U);
    CHECK(radiation_sources({0.0F, 0.0F, 1.0F}) == 1U);
    CHECK(radiation_sources({1.0F, 1.0F, 1.0F}) == 1U);
    CHECK_FALSE(radiation_sources({1.0F, nan}));
    CHECK_FALSE(radiation_sources({infinity, 0.0F, 1.0F}));
    CHECK_FALSE(radiation_sources({0.0F, 2.0F, nan}));
}

TEST_CASE("A game sample carries menu, movement and reaction data from the same frame",
    "[fallout-gamebryo][sample]") {
    ObservationFacts facts{.at = {},
        .epoch = 3,
        .frame = 8,
        .player = 0x14U,
        .movement = Movement{.cell = 42U}};
    constexpr ModeSample vats{.mode = Mode::vats_selection, .selection = VatsSelection::target};
    constexpr auto flags = actor_movement::sneaking | actor_movement::walking | 1U;
    constexpr ReactionState raw{.knocked_state = 2U, .animation_action = 14};
    const auto sample = make_game_sample(facts, vats, PlayerAnimation::melee_attack, raw, flags);
    CHECK(sample.observation.frame == 8U);
    CHECK(sample.observation.mode == Mode::vats_selection);
    CHECK(sample.vats_selection == VatsSelection::target);
    CHECK(sample.raw_reaction.value_or(ReactionState{}).knocked_state == 2U);
    CHECK(sample.observation.weapon.kind == WeaponClass::unarmed);
    CHECK(sample.observation.movement.value_or(Movement{}).gait == Gait::sneak);
    CHECK(sample.sneaking);

    facts.movement = Movement{.airborne = true};
    facts.weapon.kind = WeaponClass::rifle;
    const auto airborne = make_game_sample(facts,
        {.mode = Mode::gameplay},
        PlayerAnimation::melee_attack,
        std::nullopt,
        flags);
    CHECK(airborne.observation.weapon.kind == WeaponClass::rifle);
    CHECK(airborne.observation.movement.value_or(Movement{}).gait == Gait::none);
    CHECK_FALSE(airborne.vats_selection);
    CHECK_FALSE(airborne.raw_reaction);

    facts.movement.reset();
    facts.weapon = {};
    const auto idle = make_game_sample(facts,
        {.mode = Mode::menu, .menu = Menu::inventory},
        PlayerAnimation::other,
        std::nullopt,
        flags);
    CHECK(idle.observation.menu == Menu::inventory);
    CHECK(idle.observation.weapon.kind == WeaponClass::none);
    CHECK_FALSE(idle.observation.movement);
    CHECK(idle.sneaking);
}
} // namespace
