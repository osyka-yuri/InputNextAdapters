#include "native_state.hpp"

#include "diagnostics.hpp"
#include "event_reducer.hpp"
#include "native_combat.hpp"
#include "native_game.hpp"
#include "native_player.hpp"
#include "runtime_layout.hpp"

#include <fallout_gamebryo/diagnostics.hpp>
#include <fallout_gamebryo/game_menu.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>

#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>

namespace fallout3_adapter {
namespace {
namespace menu_type = fallout_gamebryo::menu_type;
using fallout_gamebryo::Menu;
using fallout_gamebryo::Mode;
using fallout_gamebryo::WeaponClass;
using std::chrono::steady_clock;
} // namespace

void NativeState::on_dry_fire() noexcept {
    loop_.dry_fire([] noexcept {
        const auto* player = current_player();
        const auto* weapon = player ? equipped_weapon(*player) : nullptr;
        return std::pair{form_id(player), form_id(weapon)};
    });
}

void NativeState::on_hit(Actor* target, const ActorHitData& hit, bool is_explosion) noexcept {
    if (!loop_.accepting_events() || target == nullptr) {
        return;
    }
    const auto* player = current_player();
    if (player == nullptr) {
        return;
    }
    const bool incoming = target == player;
    if (!incoming && hit.source != player) {
        return;
    }
    const HitForms forms{.source = form_id(hit.source),
        .target = form_id(target),
        .weapon = form_id(hit.weapon),
        .weapon_class = classify_weapon(hit.weapon)};
    if (const auto signal = read_hit_signal(hit, forms, incoming, is_explosion)) {
        const auto captured_at = steady_clock::now();
        if (settings_.diagnostics) {
            fallout_gamebryo::log_hit_sample(log,
                *signal,
                {.weapon = forms.weapon,
                    .flags = hit.flags,
                    .hit_location = hit.hit_location,
                    .health_dmg = hit.health_dmg,
                    .limb_dmg = hit.limb_dmg,
                    .block_dt_mod = hit.block_dt_mod},
                loop_.capture().frame(),
                captured_at);
        }
        loop_.enqueue(*signal, captured_at);
    }
}

void NativeState::on_attack(Actor* actor, std::uint32_t anim_group, bool succeeded) noexcept {
    if (!loop_.accepting_events() || actor == nullptr) {
        return;
    }
    const auto* player = current_player();
    if (player == nullptr || actor != player) {
        return;
    }
    const auto weapon = read_equipped_weapon(*player);
    if (settings_.diagnostics) {
        log_attack_probe(loop_.capture().frame(),
            anim_group,
            weapon.id,
            weapon.loaded_ammo ? static_cast<std::int32_t>(*weapon.loaded_ammo) : -1,
            succeeded);
    }
    if (!succeeded) {
        return;
    }
    // Actor::Attack runs inside target_main_loop before the main loop advances the frame.
    const auto upcoming_frame = loop_.capture().frame() + 1U;
    if (fallout_gamebryo::is_firearm(weapon.kind)) {
        loop_.enqueue(GameSignal{.kind = GameSignalKind::fire_weapon,
                          .source = form_id(player),
                          .form = weapon.id,
                          .weapon_class = weapon.kind,
                          .automatic = weapon.automatic,
                          .has_ammo_tracking = weapon.loaded_ammo.has_value()},
            std::nullopt,
            upcoming_frame);
    } else if (weapon.kind == WeaponClass::thrown) {
        loop_.enqueue(NativeSignal{.kind = NativeSignalKind::thrown,
                          .source = form_id(player),
                          .form = weapon.id,
                          .weapon_class = weapon.kind},
            std::nullopt,
            upcoming_frame);
    }
}

void NativeState::on_lockpick_broken() noexcept {
    if (!loop_.accepting_events() || !is_menu_visible(menu_type::lockpick)) {
        return;
    }
    const auto player_id = form_id(current_player());
    if (player_id == 0U) {
        return;
    }
    loop_.enqueue(NativeSignal{.mode = Mode::menu,
        .menu = Menu::lockpick,
        .kind = NativeSignalKind::lockpick_broken,
        .source = player_id,
        .target = player_id});
}

void NativeState::on_terminal_failure() noexcept {
    if (!loop_.accepting_events()) {
        return;
    }
    const auto captured_at = steady_clock::now();
    if (!is_terminal_menu_visible() &&
        !fallout_gamebryo::recently_in_terminal(loop_.capture().last(), captured_at)) {
        return;
    }
    const auto player_id = form_id(current_player());
    if (player_id == 0U) {
        return;
    }
    loop_.enqueue(NativeSignal{.mode = Mode::menu,
                      .menu = Menu::terminal,
                      .kind = NativeSignalKind::terminal_hack_failed,
                      .source = player_id,
                      .target = player_id},
        captured_at);
}

void NativeState::on_repair(Actor* actor, TESForm* item) noexcept {
    if (!loop_.accepting_events() || actor == nullptr ||
        (!is_menu_visible(menu_type::repair) && !is_menu_visible(repair_services_menu))) {
        return;
    }
    const auto* player = current_player();
    if (player == nullptr || actor != player) {
        return;
    }
    const auto player_id = form_id(player);
    loop_.enqueue(GameSignal{.mode = Mode::menu,
        .menu = Menu::repair,
        .kind = GameSignalKind::repair_item,
        .source = player_id,
        .target = item != nullptr ? form_id(item) : player_id});
}

void NativeState::on_equip(Actor* actor, TESForm* item) noexcept {
    if (!loop_.accepting_events() || actor == nullptr || item == nullptr ||
        !is_equippable_gear(item->type_id) || !is_menu_visible(menu_type::inventory)) {
        return;
    }
    const auto* player = current_player();
    if (player == nullptr || actor != player) {
        return;
    }
    loop_.enqueue(NativeSignal{.mode = Mode::menu,
        .menu = Menu::inventory,
        .kind = NativeSignalKind::item_equipped,
        .source = form_id(player),
        .form = form_id(item)});
}

void NativeState::on_misc_stat(std::int32_t stat_id, std::int32_t delta) noexcept {
    if (!loop_.accepting_events() || stat_id < 0 || delta <= 0) {
        return;
    }
    const auto player_id = form_id(current_player());
    if (player_id == 0U) {
        return;
    }
    loop_.enqueue(GameSignal{.kind = GameSignalKind::misc_stat_change,
        .source = player_id,
        .detail = static_cast<std::uint32_t>(stat_id),
        .delta = delta});
}

} // namespace fallout3_adapter
