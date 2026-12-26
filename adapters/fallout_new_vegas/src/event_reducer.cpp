#include "event_reducer.hpp"

#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/signals.hpp>
#include <inputnext_adapters/body_program.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>

namespace fallout_new_vegas {
namespace {
using fallout_gamebryo::Event;
using fallout_gamebryo::EventKind;
using fallout_gamebryo::Mode;
using fallout_gamebryo::MonoTime;

constexpr auto correlation_window = std::chrono::milliseconds{150};

// Match the full stat code from ShowOff 1.84 internal/decoding.h.
// NOLINTNEXTLINE(performance-enum-size)
enum class MiscStat : std::uint32_t {
    doctor_bags_used = 26,
    challenges_completed = 27,
    items_crafted = 32,
    items_repaired = 34,
};

bool combat_mode(Mode mode) noexcept {
    return mode == Mode::gameplay || mode == Mode::vats_playback;
}

bool expired(MonoTime sampled_at, MonoTime now) noexcept {
    return sampled_at > now || sampled_at < now - correlation_window;
}

bool same_discharge(const GameSignal& fire, const GameSignal& projectile) noexcept {
    return fire.source == projectile.source && fire.form == projectile.form &&
           fire.mode == projectile.mode &&
           (fire.frame > projectile.frame ? fire.frame - projectile.frame
                                          : projectile.frame - fire.frame) <= 1U;
}

std::optional<EventKind> stat_kind(std::uint32_t id) noexcept {
    switch (static_cast<MiscStat>(id)) {
    case MiscStat::doctor_bags_used:
        return EventKind::aid;
    case MiscStat::items_crafted:
        return EventKind::craft;
    case MiscStat::items_repaired:
        return EventKind::repair;
    case MiscStat::challenges_completed:
        return EventKind::progress;
    default:
        return fallout_gamebryo::common_stat_kind(id);
    }
}
} // namespace

void SignalTranslator::reset(std::uint64_t epoch) noexcept {
    epoch_ = epoch;
    events_ = {};
    cancel_pending_shots();
    recent_projectiles_ = {};
    next_projectile_identity_ = 0;
}

void SignalTranslator::advance(MonoTime now) noexcept {
    expire(now);
}

void SignalTranslator::cancel_pending_shots() noexcept {
    pending_fires_ = {};
    pending_projectiles_ = {};
}

void SignalTranslator::expire(MonoTime now) noexcept {
    for (auto& fire : pending_fires_) {
        if (fire && expired(fire->signal.at, now)) {
            fire.reset();
        }
    }
    for (auto& projectile : pending_projectiles_) {
        if (projectile && expired(projectile->at, now)) {
            projectile.reset();
        }
    }
}

std::optional<Event> SignalTranslator::match_fire(const GameSignal& fire) noexcept {
    const auto projectile_count =
        std::max(1U, static_cast<unsigned int>(fire.projectiles_per_shot));
    auto remaining = projectile_count;
    for (auto& projectile : pending_projectiles_) {
        if (projectile && same_discharge(fire, *projectile)) {
            projectile.reset();
            if (--remaining == 0U) {
                break;
            }
        }
    }
    const bool paired = remaining < projectile_count;
    if (remaining != 0U) {
        const auto free =
            std::ranges::find_if(pending_fires_, [](const auto& slot) { return !slot; });
        if (free != pending_fires_.end()) {
            *free = PendingFire{.signal = fire, .remaining = remaining, .emitted = paired};
        }
    }
    return paired ? std::optional{events_.make_event(fire, EventKind::shot)} : std::nullopt;
}

bool SignalTranslator::repeated_projectile(const GameSignal& signal) noexcept {
    if (signal.projectile == 0U) {
        return false;
    }
    if (std::ranges::any_of(recent_projectiles_, [&](const ProjectileIdentity& previous) {
            return previous.reference == signal.projectile && !expired(previous.at, signal.at);
        })) {
        return true;
    }
    recent_projectiles_[next_projectile_identity_] = {.at = signal.at,
        .reference = signal.projectile};
    next_projectile_identity_ = (next_projectile_identity_ + 1U) % recent_projectiles_.size();
    return false;
}

std::optional<Event> SignalTranslator::match_projectile(const GameSignal& projectile) noexcept {
    if (repeated_projectile(projectile)) {
        return std::nullopt;
    }
    auto* oldest = static_cast<std::optional<PendingFire>*>(nullptr);
    for (auto& candidate : pending_fires_) {
        if (candidate && same_discharge(candidate->signal, projectile) &&
            (oldest == nullptr || !*oldest || candidate->signal.at < (*oldest)->signal.at)) {
            oldest = &candidate;
        }
    }
    if (oldest != nullptr && *oldest) {
        auto& fire = **oldest;
        const auto event = fire.emitted
                               ? std::nullopt
                               : std::optional{events_.make_event(fire.signal, EventKind::shot)};
        fire.emitted = true;
        if (--fire.remaining == 0U) {
            oldest->reset();
        }
        return event;
    }
    const auto free =
        std::ranges::find_if(pending_projectiles_, [](const auto& slot) { return !slot; });
    if (free != pending_projectiles_.end()) {
        *free = projectile;
    }
    return std::nullopt;
}

std::optional<Event> SignalTranslator::translate(const NativeSignal& signal,
    std::uint32_t player) noexcept {
    if (player == 0U || signal.epoch != epoch_) {
        return std::nullopt;
    }
    if (signal.kind == NativeSignalKind::hit_received) {
        return events_.translate_hit(signal, player);
    }
    return signal.source == player ? events_.translate_action(signal) : std::nullopt;
}

std::optional<Event> SignalTranslator::translate(const GameSignal& signal,
    std::uint32_t player) noexcept {
    if (player == 0U || signal.epoch != epoch_ || signal.source != player) {
        return std::nullopt;
    }
    switch (signal.kind) {
    case GameSignalKind::fire_weapon:
    case GameSignalKind::projectile_create:
        return translate_discharge(signal);
    case GameSignalKind::misc_stat_change:
        return events_.translate_stat(signal, stat_kind(signal.detail));
    case GameSignalKind::terminal_hacked:
        if (signal.target == 0U || signal.mode != Mode::menu ||
            !fallout_gamebryo::menu_allows(signal.menu, EventKind::terminal_success)) {
            return std::nullopt;
        }
        return events_.make_event(signal, EventKind::terminal_success);
    }
    return std::nullopt;
}

std::optional<Event> SignalTranslator::translate_discharge(const GameSignal& signal) noexcept {
    const bool firing = signal.kind == GameSignalKind::fire_weapon;
    if (!combat_mode(signal.mode) || signal.form == 0U ||
        (firing && !fallout_gamebryo::is_firearm(signal.weapon_class))) {
        return std::nullopt;
    }
    expire(signal.at);
    return firing ? match_fire(signal) : match_projectile(signal);
}
} // namespace fallout_new_vegas
