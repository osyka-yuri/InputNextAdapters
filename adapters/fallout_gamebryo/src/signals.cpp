#include <fallout_gamebryo/signals.hpp>

#include <fallout_gamebryo/model.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>

namespace fallout_gamebryo {
std::optional<EventKind> common_stat_kind(std::uint32_t id) noexcept {
    switch (id) {
    case 0U: // Quests completed
    case 1U: // Locations discovered
        return EventKind::progress;
    case 4U: // Locks picked
        return EventKind::pick_lock;
    case 6U: // Stimpaks
    case 7U: // Rad-X
    case 8U: // RadAway
    case 9U: // Chems
        return EventKind::aid;
    default:
        return std::nullopt;
    }
}

std::optional<Event> SignalReducer::make_menu_event(const NativeSignal& signal,
    EventKind kind,
    std::uint32_t reference) noexcept {
    if (reference == 0U || signal.mode != Mode::menu || !menu_allows(signal.menu, kind)) {
        return std::nullopt;
    }
    return make_event(signal, kind);
}

bool SignalReducer::repeated_hit(const NativeSignal& signal) noexcept {
    if (signal.hit_reference == 0U) {
        return false;
    }
    if (std::ranges::any_of(recent_hits_, [&](const HitIdentity& previous) {
            return previous.reference == signal.hit_reference && previous.source == signal.source &&
                   previous.target == signal.target && previous.frame == signal.frame &&
                   previous.explosion == signal.explosion_damage;
        })) {
        return true;
    }
    recent_hits_[next_hit_identity_] = {.reference = signal.hit_reference,
        .source = signal.source,
        .target = signal.target,
        .frame = signal.frame,
        .explosion = signal.explosion_damage};
    next_hit_identity_ = (next_hit_identity_ + 1U) % recent_hits_.size();
    return false;
}

bool SignalReducer::repeated_player_blast(const NativeSignal& signal) noexcept {
    if (std::ranges::any_of(recent_player_blasts_, [&](const BlastIdentity& previous) {
            return previous.reference == signal.hit_reference &&
                   fresh(previous.at, signal.at, std::chrono::milliseconds{150});
        })) {
        return true;
    }
    recent_player_blasts_[next_blast_identity_] = {.at = signal.at,
        .reference = signal.hit_reference};
    next_blast_identity_ = (next_blast_identity_ + 1U) % recent_player_blasts_.size();
    return false;
}

std::optional<Event> SignalReducer::translate_hit(const NativeSignal& signal,
    std::uint32_t player) noexcept {
    const bool target_is_player = signal.target == player;
    const bool incoming = target_is_player && (signal.source != player || signal.explosion_damage);
    const bool outgoing = signal.source == player && signal.target != 0U && signal.target != player;
    const bool confirmed_block =
        incoming && !signal.explosion_damage && signal.hit_outcome == HitOutcome::blocked;
    const bool selection_damage =
        signal.mode == Mode::vats_selection && incoming && signal.confirmed_damage;
    if ((!signal.confirmed_damage && !confirmed_block) ||
        (signal.mode != Mode::gameplay && signal.mode != Mode::vats_playback &&
            !selection_damage) ||
        (!incoming && !outgoing) || repeated_hit(signal)) {
        return std::nullopt;
    }
    if (!signal.explosion_damage) {
        return make_event(signal, EventKind::hit);
    }
    if (incoming) {
        return make_event(signal, EventKind::explosion);
    }
    if (signal.hit_reference == 0U) {
        return make_event(signal, EventKind::hit);
    }
    return repeated_player_blast(signal)
               ? std::nullopt
               : std::optional{make_event(signal, EventKind::explosion_dealt)};
}

std::optional<Event> SignalReducer::translate_action(const NativeSignal& signal) noexcept {
    const bool can_attack = signal.mode == Mode::gameplay || signal.mode == Mode::vats_playback;
    switch (signal.kind) {
    case NativeSignalKind::dry_fire:
        if (signal.mode == Mode::gameplay && signal.form != 0U && is_firearm(signal.weapon_class)) {
            return make_event(signal, EventKind::dry_fire);
        }
        break;
    case NativeSignalKind::melee_swing:
        if (can_attack && (signal.weapon_class == WeaponClass::unarmed ||
                              signal.weapon_class == WeaponClass::melee)) {
            return make_event(signal, EventKind::melee_swing);
        }
        break;
    case NativeSignalKind::thrown:
        if (can_attack && signal.weapon_class == WeaponClass::thrown) {
            return make_event(signal, EventKind::thrown);
        }
        break;
    case NativeSignalKind::item_equipped:
        return make_menu_event(signal, EventKind::equip, signal.form);
    case NativeSignalKind::lockpick_broken:
        return make_menu_event(signal, EventKind::break_lockpick, signal.target);
    case NativeSignalKind::terminal_hack_failed:
        return make_menu_event(signal, EventKind::terminal_failure, signal.target);
    case NativeSignalKind::vats_select:
        if (signal.mode == Mode::vats_selection) {
            return make_event(signal, EventKind::vats_select);
        }
        break;
    case NativeSignalKind::vats_accept:
        if (signal.mode == Mode::vats_playback) {
            auto event = make_event(signal, EventKind::vats_accept);
            event.mode = Mode::vats_selection;
            return event;
        }
        break;
    case NativeSignalKind::hit_received:
        break;
    }
    return std::nullopt;
}

} // namespace fallout_gamebryo
