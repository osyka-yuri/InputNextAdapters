#include "event_reducer.hpp"

#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <chrono>
#include <cstdint>
#include <optional>

namespace fallout3_adapter {
namespace {
using fallout_gamebryo::Event;
using fallout_gamebryo::EventKind;
using fallout_gamebryo::Mode;
using fallout_gamebryo::MonoTime; // NOLINT(misc-include-cleaner)

constexpr auto correlation_window = std::chrono::milliseconds{150};

bool combat_mode(Mode mode) noexcept {
    return mode == Mode::gameplay || mode == Mode::vats_playback;
}

std::optional<EventKind> stat_kind(std::uint32_t id) noexcept {
    constexpr auto computers_hacked = 5U;
    if (id == computers_hacked) {
        return EventKind::terminal_success;
    }
    return fallout_gamebryo::common_stat_kind(id);
}
} // namespace

void SignalTranslator::reset(std::uint64_t epoch) noexcept {
    epoch_ = epoch;
    events_ = {};
    cancel_pending_shots();
}

void SignalTranslator::advance(MonoTime now) noexcept {
    if (pending_fire_ && !fallout_gamebryo::fresh(pending_fire_->at, now, correlation_window)) {
        pending_fire_.reset();
    }
}

void SignalTranslator::cancel_pending_shots() noexcept {
    pending_fire_.reset();
}

std::optional<Event> SignalTranslator::translate(const NativeSignal& signal,
    std::uint32_t player) noexcept {
    if (player == 0U || epoch_ == 0U || signal.epoch != epoch_) {
        return std::nullopt;
    }
    if (signal.kind == NativeSignalKind::hit_received) {
        if (signal.source == 0U && !signal.explosion_damage) {
            return std::nullopt;
        }
        return events_.translate_hit(signal, player);
    }
    return signal.source == player ? events_.translate_action(signal) : std::nullopt;
}

std::optional<Event> SignalTranslator::translate(const GameSignal& signal,
    std::uint32_t player) noexcept {
    if (player == 0U || epoch_ == 0U || signal.epoch != epoch_ || signal.source != player) {
        return std::nullopt;
    }
    switch (signal.kind) {
    case GameSignalKind::fire_weapon:
    case GameSignalKind::ammo_spent:
        return translate_discharge(signal);
    case GameSignalKind::misc_stat_change:
        return events_.translate_stat(signal, stat_kind(signal.detail));
    case GameSignalKind::repair_item:
        if (signal.target == 0U || signal.mode != Mode::menu ||
            !fallout_gamebryo::menu_allows(signal.menu, EventKind::repair)) {
            return std::nullopt;
        }
        return events_.make_event(signal, EventKind::repair);
    }
    return std::nullopt;
}

std::optional<Event> SignalTranslator::translate_discharge(const GameSignal& signal) noexcept {
    if (!combat_mode(signal.mode) || signal.form == 0U ||
        !fallout_gamebryo::is_firearm(signal.weapon_class)) {
        return std::nullopt;
    }
    advance(signal.at);
    if (signal.kind == GameSignalKind::fire_weapon) {
        if (!signal.has_ammo_tracking) {
            // Weapons without tracked clip ammo confirm directly from Actor::Attack success.
            pending_fire_.reset();
            return events_.make_event(signal, EventKind::shot);
        }
        pending_fire_ = PendingFire{.at = signal.at,
            .frame = signal.frame,
            .weapon = signal.form,
            .mode = signal.mode};
        return std::nullopt;
    }

    // Ammo-spend observations follow Actor::Attack hooks in the main-loop frame. An unmatched
    // ammo delta remains a valid fallback for a discharge path that bypasses those hooks.
    if (pending_fire_ && pending_fire_->weapon == signal.form &&
        pending_fire_->mode == signal.mode && signal.frame >= pending_fire_->frame &&
        signal.frame - pending_fire_->frame <= 1U) {
        const auto fire_at = pending_fire_->at;
        pending_fire_.reset();
        auto event = events_.make_event(signal, EventKind::shot);
        event.at = fire_at;
        return event;
    }
    return events_.make_event(signal, EventKind::shot);
}
} // namespace fallout3_adapter
