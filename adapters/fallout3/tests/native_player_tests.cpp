#include "live_probes.hpp"
#include "native_observation.hpp"
#include "native_player.hpp"
#include "runtime_layout.hpp"

#include <catch2/catch_test_macros.hpp>
#include <fallout_gamebryo/combat.hpp>
#include <fallout_gamebryo/game_sample.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace {
namespace weapon_type = fallout_gamebryo::weapon_type_code;
using namespace fallout3_adapter;
using namespace fallout_gamebryo;

// The native adapter is x86-only. Populate the slots read by the real sampler with
// local getters so tests exercise the calling convention without loading Fallout 3.
template <std::size_t Size, typename Getter>
void bind_slot(std::array<void*, Size>& table, std::size_t offset, Getter getter) {
    static_assert(sizeof(getter) == sizeof(void*));
    // The engine table stores raw x86 code addresses, including nonvirtual member getters.
    // NOLINTNEXTLINE(bugprone-bitwise-pointer-cast)
    table.at(offset / sizeof(void*)) = std::bit_cast<void*>(getter);
}

struct TestProcess : BaseProcess {
    std::array<void*, (process_vtable::get_rads_c / sizeof(void*)) + 1U> slots{};
    EntryData equipped{};
    EntryData clip{};
    CharacterControllerView controller{};
    std::int32_t action{-1};
    unsigned int ammo_reads{};
    unsigned int high_reads{};
    unsigned int middle_reads{};

    TestProcess() : BaseProcess{} {
        vtable = slots.data();
        bind_slot(slots, process_vtable::get_weapon_info, &TestProcess::get_weapon);
        bind_slot(slots, process_vtable::get_ammo_info, &TestProcess::get_ammo);
        bind_slot(slots, process_vtable::get_current_anim_action, &TestProcess::get_action);
        bind_slot(slots, process_vtable::is_aiming, &TestProcess::aiming);
        bind_slot(slots, process_vtable::is_weapon_out, &TestProcess::drawn);
        bind_slot(slots, process_vtable::is_ready_for_anim, &TestProcess::ready);
        bind_slot(slots, process_vtable::get_knocked_state, &TestProcess::knocked);
        bind_slot(slots, process_vtable::get_character_controller, &TestProcess::get_controller);
        bind_slot(slots, process_vtable::get_rads_a, &TestProcess::no_rads);
        bind_slot(slots, process_vtable::get_rads_b, &TestProcess::no_rads);
        bind_slot(slots, process_vtable::get_rads_c, &TestProcess::rads);
    }

    EntryData* get_weapon() noexcept { return &equipped; }

    EntryData* get_ammo() noexcept {
        ++ammo_reads;
        return &clip;
    }

    std::int32_t get_action() noexcept {
        ++high_reads;
        return action;
    }

    bool ready() noexcept {
        ++high_reads;
        return true;
    }

    bool aiming() noexcept {
        ++middle_reads;
        return true;
    }

    bool drawn() noexcept {
        ++middle_reads;
        return true;
    }

    std::int32_t knocked() noexcept {
        ++middle_reads;
        return 0x102;
    }

    const CharacterControllerView* get_controller() noexcept {
        ++middle_reads;
        return &controller;
    }

    float no_rads() noexcept {
        ++middle_reads;
        return 0.0F;
    }

    float rads() noexcept {
        ++middle_reads;
        return 1.0F;
    }
};

// As in the native hooks, __fastcall accepts the engine's this pointer in ECX and ignores EDX.
float __fastcall current_value([[maybe_unused]] ActorValueOwner* owner,
    [[maybe_unused]] void* edx,
    std::uint32_t id) noexcept {
    if (id == actor_val::health) {
        return 60.0F;
    }
    return id == actor_val::action_points ? 25.0F : 750.0F;
}

float __fastcall maximum_value([[maybe_unused]] ActorValueOwner* owner,
    [[maybe_unused]] void* edx,
    [[maybe_unused]] std::uint32_t id) noexcept {
    return 100.0F;
}

std::uint32_t __fastcall movement_flags([[maybe_unused]] ActorMover* mover,
    [[maybe_unused]] void* edx) noexcept {
    return actor_movement::sneaking | actor_movement::walking | 1U;
}

struct PlayerFixture {
    std::array<void*, 9> values{};
    std::array<void*, 9> movement{};
    TestProcess process;
    PlayerCharacter player{};
    ActorMover mover{};
    TESObjectWEAP weapon{};
    TESForm ammo{};

    PlayerFixture() {
        bind_slot(values, avo_vtable::current_actor_value, &current_value);
        bind_slot(values, avo_vtable::permanent_actor_value, &maximum_value);
        bind_slot(movement, actor_mover_vtable::get_movement_flags, &movement_flags);
        player.av_owner.vtable = values.data();
        mover.vtable = movement.data();
        player.actor_mover = &mover;
        player.base_process = &process;
        player.ref_id = 0x14U;
        player.third_person = 1U;
        player.unk_5a9 = 3U;
        weapon.type_id = form_type::weapon;
        weapon.ref_id = 0x123U;
        weapon.e_weapon_type = weapon_type::two_hand_rifle;
        weapon.ammo_use = 1U;
        weapon.ammo_form = &ammo;
        ammo.type_id = form_type::ammo;
        process.equipped.type = &weapon;
        process.clip.type = &ammo;
        process.clip.count_delta = 4;
    }

    GameSample sample(LiveProbes* probes = nullptr) {
        return sample_player(player,
            {.at = {}, .player = player.ref_id},
            {.mode = Mode::gameplay},
            probes);
    }
};

TEST_CASE_METHOD(PlayerFixture,
    "Fallout 3 player sampling preserves actor, process and probe data",
    "[fallout3][player]") {
    process.action = anim_action::reload;
    process.controller.character_context.state = hk_state::in_air;
    LiveProbes probes;
    const auto frame = sample(&probes);
    const auto& observation = frame.observation;
    CHECK(observation.health.value_or(LedHealthSample{}).current == 60.0F);
    CHECK(observation.action_points_ratio == 0.25F);
    CHECK(observation.radiation == 0.75F);
    CHECK(observation.radiation_sources == 1U);
    CHECK(observation.reaction == PlayerReaction::knocked_down);
    CHECK(frame.raw_reaction.value_or(ReactionState{}).knocked_state == 2U);
    CHECK(observation.reloading);
    CHECK(observation.aiming);
    CHECK(observation.weapon.id == weapon.ref_id);
    CHECK(observation.weapon.ready);
    CHECK(observation.weapon.drawn);
    CHECK(observation.weapon.loaded_ammo == 4U);
    CHECK(process.ammo_reads == 1U);
    CHECK(frame.sneaking);
    CHECK(observation.movement.value_or(Movement{}).airborne);
    CHECK(probes.cc_state == hk_state::in_air);
    CHECK(probes.player_5a8 == 1U);
    CHECK(probes.player_5a9 == 3U);
    CHECK(probes.anim_action == anim_action::reload);
    CHECK(probes.proc_level == process_level::high);

    process.controller.character_context.state = 3U;
    const auto grounded = sample().observation.movement.value_or(Movement{});
    CHECK_FALSE(grounded.airborne);
    CHECK(grounded.gait == Gait::sneak);
}

TEST_CASE_METHOD(PlayerFixture,
    "Fallout 3 reads only getters available at the active process level",
    "[fallout3][player]") {
    process.action = anim_action::reload;
    SECTION("middle-high excludes high-only animation getters") {
        process.process_level = process_level::middle_high;
        const auto observation = sample().observation;
        CHECK(observation.weapon.drawn);
        CHECK_FALSE(observation.weapon.ready);
        CHECK_FALSE(observation.reloading);
        CHECK(observation.aiming);
        CHECK(observation.radiation_sources == 1U);
    }
    SECTION("lower levels keep dose and sneaking without accessing the controller") {
        process.process_level = 2U;
        const auto frame = sample();
        CHECK_FALSE(frame.observation.weapon.drawn);
        CHECK_FALSE(frame.observation.aiming);
        CHECK_FALSE(frame.observation.reaction);
        CHECK_FALSE(frame.observation.movement);
        CHECK(frame.observation.radiation == 0.75F);
        CHECK_FALSE(frame.observation.radiation_sources);
        CHECK(frame.sneaking);
        CHECK(process.middle_reads == 0U);
    }
    SECTION("loading screen does not sample the process") {
        const auto frame = sample_player(player,
            {.at = {}, .player = player.ref_id},
            {.mode = Mode::unavailable, .menu = Menu::other},
            nullptr);
        CHECK(frame.observation.mode == Mode::unavailable);
        CHECK(frame.observation.menu == Menu::other);
        CHECK_FALSE(frame.observation.health);
        CHECK(process.middle_reads == 0U);
        CHECK(process.ammo_reads == 0U);
    }
    CHECK(process.high_reads == 0U);
}

TEST_CASE_METHOD(PlayerFixture, "Fallout 3 checks clip ownership and count", "[fallout3][player]") {
    std::optional<std::uint32_t> expected;
    FormListNode next{.item = &ammo};
    BGSListForm list{};
    list.type_id = form_type::list_form;
    SECTION("an empty magazine is a valid reading") {
        process.clip.count_delta = 0;
        expected = 0U;
    }
    SECTION("ammo lists accept a matching later entry") {
        list.list.next = &next;
        weapon.ammo_form = &list;
        expected = 4U;
    }
    SECTION("cyclic list with no match terminates") {
        list.list.next = &list.list;
        weapon.ammo_form = &list;
    }
    SECTION("negative ammo is unknown") {
        process.clip.count_delta = -1;
    }
    SECTION("wrong type") {
        ammo.type_id = form_type::armor;
    }
    SECTION("no clip") {
        process.clip.type = nullptr;
    }
    CHECK(read_equipped_weapon(player).loaded_ammo == expected);
    CHECK(process.ammo_reads == 1U);
}

TEST_CASE_METHOD(PlayerFixture,
    "Fallout 3 never queries the clip when it cannot apply",
    "[fallout3][player]") {
    SECTION("no ammo form") {
        weapon.ammo_form = nullptr;
    }
    SECTION("no ammo usage") {
        weapon.ammo_use = 0U;
    }
    SECTION("melee weapon") {
        weapon.e_weapon_type = weapon_type::one_hand_melee;
    }
    SECTION("unarmed") {
        process.equipped.type = nullptr;
    }
    SECTION("missing process") {
        player.base_process = nullptr;
    }
    SECTION("missing process table") {
        process.vtable = nullptr;
    }
    SECTION("non-weapon form in the equipped slot") {
        process.equipped.type = &ammo;
    }
    CHECK_FALSE(read_equipped_weapon(player).loaded_ammo);
    CHECK(process.ammo_reads == 0U);
}

TEST_CASE_METHOD(PlayerFixture,
    "Missing actor and movement tables leave independent player data intact",
    "[fallout3][player]") {
    player.av_owner.vtable = nullptr;
    mover.vtable = nullptr;
    const auto frame = sample();
    CHECK_FALSE(frame.observation.health);
    CHECK_FALSE(frame.observation.radiation);
    CHECK_FALSE(frame.observation.radiation_sources);
    CHECK_FALSE(frame.observation.movement);
    CHECK_FALSE(frame.sneaking);
    CHECK(frame.observation.weapon.loaded_ammo == 4U);
    CHECK(frame.observation.aiming);
}

TEST_CASE("Fallout 3 keeps its own attack range and special idle", "[fallout3][player]") {
    CHECK(classify_animation(1) == PlayerAnimation::other);
    CHECK(classify_animation(2) == PlayerAnimation::melee_attack);
    CHECK(classify_animation(6) == PlayerAnimation::melee_attack);
    CHECK(classify_animation(7) == PlayerAnimation::other);
    CHECK(classify_animation(12) == PlayerAnimation::special_idle);
}
} // namespace
