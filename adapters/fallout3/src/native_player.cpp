#include "native_player.hpp"

#include "live_probes.hpp"
#include "native_combat.hpp"
#include "native_observation.hpp"
#include "runtime_layout.hpp"

#include <fallout_gamebryo/game_sample.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>

namespace fallout3_adapter {
namespace {
using fallout_gamebryo::ObservationFacts;
using fallout_gamebryo::ReactionState;
using fallout_gamebryo::Weapon;

// Offsets in runtime_layout.hpp are byte offsets into the x86 virtual table.
template <typename Result, typename Owner, typename... Args>
[[nodiscard]] Result read_virtual(Owner& owner, std::size_t offset, Args... args) noexcept {
    using Getter = Result(__thiscall*)(Owner*, Args...);
    static_assert(sizeof(Getter) == sizeof(void*));
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const auto getter = reinterpret_cast<Getter>(owner.vtable[offset / sizeof(void*)]);
    return getter(&owner, args...);
}

[[nodiscard]] bool list_contains(const BGSListForm& list_form, const TESForm* target) noexcept {
    constexpr std::size_t max_nodes = 1024U;
    const auto* node = &list_form.list;
    for (std::size_t i = 0U; i < max_nodes && node != nullptr; ++i) {
        if (node->item == target) {
            return true;
        }
        node = node->next;
    }
    return false;
}

[[nodiscard]] bool accepts_ammo(const TESForm& configured, const TESForm& selected) noexcept {
    if (selected.type_id != form_type::ammo) {
        return false;
    }
    if (&configured == &selected) {
        return true;
    }
    return configured.type_id == form_type::list_form &&
           list_contains(static_cast<const BGSListForm&>(configured), &selected);
}

void capture_actor_values(PlayerCharacter& player,
    BaseProcess& process,
    ObservationFacts& facts) noexcept {
    auto& owner = player.av_owner;
    if (owner.vtable == nullptr) {
        return;
    }
    const auto current = [&](std::uint32_t id) noexcept {
        return read_virtual<float>(owner, avo_vtable::current_actor_value, id);
    };
    const auto maximum = [&](std::uint32_t id) noexcept {
        return read_virtual<float>(owner, avo_vtable::permanent_actor_value, id);
    };
    facts.health_current = current(actor_val::health);
    facts.health_maximum = maximum(actor_val::health);
    facts.action_points_current = current(actor_val::action_points);
    facts.action_points_maximum = maximum(actor_val::action_points);
    facts.in_combat = player.is_in_combat != 0U;
    facts.radiation = fallout_gamebryo::radiation_fraction(current(actor_val::rad_level));
    if (process.process_level <= process_level::middle_high) {
        facts.radiation_sources = fallout_gamebryo::radiation_sources(
            {read_virtual<float>(process, process_vtable::get_rads_a),
                read_virtual<float>(process, process_vtable::get_rads_b),
                read_virtual<float>(process, process_vtable::get_rads_c)});
    }
}

[[nodiscard]] std::optional<ReactionState>
capture_reaction(BaseProcess& process, std::int32_t action, ObservationFacts& facts) noexcept {
    if (process.process_level > process_level::middle_high) {
        return std::nullopt;
    }
    const auto knocked = read_virtual<std::int32_t>(process, process_vtable::get_knocked_state);
    const ReactionState state{
        .knocked_state = static_cast<std::uint8_t>(static_cast<std::uint32_t>(knocked) & 0xFFU),
        .animation_action = action};
    facts.reaction = read_player_reaction(state);
    return state;
}

[[nodiscard]] std::uint32_t capture_movement(const PlayerCharacter& player,
    BaseProcess& process,
    ObservationFacts& facts,
    LiveProbes* probes) noexcept {
    if (player.actor_mover == nullptr || player.actor_mover->vtable == nullptr) {
        return 0U;
    }
    const auto flags =
        read_virtual<std::uint32_t>(*player.actor_mover, actor_mover_vtable::get_movement_flags);
    if (process.process_level > process_level::middle_high) {
        return flags;
    }
    const auto* controller = read_virtual<const CharacterControllerView*>(process,
        process_vtable::get_character_controller);
    if (controller != nullptr) {
        const auto state = controller->character_context.state;
        if (probes != nullptr) {
            probes->cc_state = state;
        }
        facts.movement = fallout_gamebryo::Movement{.cell = form_id(player.parent_cell),
            .height = player.pos_z,
            .x = player.pos_x,
            .y = player.pos_y,
            .airborne = state == hk_state::in_air};
    }
    return flags;
}
} // namespace

const TESObjectWEAP* equipped_weapon(const Actor& actor) noexcept {
    if (actor.base_process == nullptr || actor.base_process->vtable == nullptr) {
        return nullptr;
    }
    const auto* entry =
        read_virtual<EntryData*>(*actor.base_process, process_vtable::get_weapon_info);
    const auto* form = entry != nullptr ? entry->type : nullptr;
    return form != nullptr && form->type_id == form_type::weapon
               ? static_cast<const TESObjectWEAP*>(form)
               : nullptr;
}

Weapon read_equipped_weapon(const Actor& actor) noexcept {
    const auto* weapon = equipped_weapon(actor);
    if (weapon == nullptr) {
        return {};
    }
    Weapon result{.id = form_id(weapon),
        .kind = classify_weapon(weapon),
        .automatic = (weapon->weapon_flags_1 & weapon_flag1::is_automatic) != 0U};
    if (weapon->ammo_form != nullptr && weapon->ammo_use != 0U &&
        fallout_gamebryo::is_firearm(result.kind)) {
        const auto* ammo =
            read_virtual<EntryData*>(*actor.base_process, process_vtable::get_ammo_info);
        if (ammo != nullptr && ammo->type != nullptr && ammo->count_delta >= 0 &&
            accepts_ammo(*weapon->ammo_form, *ammo->type)) {
            result.loaded_ammo = static_cast<std::uint32_t>(ammo->count_delta);
        }
    }
    return result;
}

fallout_gamebryo::GameSample sample_player(PlayerCharacter& player,
    ObservationFacts facts,
    const fallout_gamebryo::ModeSample& context,
    LiveProbes* probes) noexcept {
    if (context.mode == fallout_gamebryo::Mode::unavailable) {
        facts.mode = context.mode;
        facts.menu = context.menu;
        return {.observation = make_observation(facts)};
    }
    auto& process = *player.base_process;
    capture_actor_values(player, process, facts);
    const bool high = process.process_level == process_level::high;
    const bool middle_high = process.process_level <= process_level::middle_high;
    const auto action =
        high ? read_virtual<std::int32_t>(process, process_vtable::get_current_anim_action) : -1;
    const auto reaction = capture_reaction(process, action, facts);
    facts.reloading = is_reload_action(action);
    facts.aiming = middle_high && read_virtual<bool>(process, process_vtable::is_aiming);
    facts.weapon = read_equipped_weapon(player);
    if (facts.weapon.kind != fallout_gamebryo::WeaponClass::none) {
        facts.weapon.drawn =
            middle_high && read_virtual<bool>(process, process_vtable::is_weapon_out);
        facts.weapon.ready = high && read_virtual<bool>(process, process_vtable::is_ready_for_anim);
    }
    if (probes != nullptr) {
        probes->proc_level = process.process_level;
        probes->anim_action = action;
        probes->player_5a8 = player.third_person;
        probes->player_5a9 = player.unk_5a9;
    }
    const auto flags = capture_movement(player, process, facts, probes);
    return fallout_gamebryo::make_game_sample(facts,
        context,
        classify_animation(action),
        reaction,
        flags);
}
} // namespace fallout3_adapter
