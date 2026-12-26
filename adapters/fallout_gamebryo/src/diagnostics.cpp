#include <fallout_gamebryo/diagnostics.hpp>

#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/settings.hpp>
#include <fallout_gamebryo/signals.hpp>
#include <input_next_effects.h>
#include <inputnext_adapters/output_session.hpp>

#include <chrono>
#include <cstdint>
#include <format>
#include <optional>
#include <string_view>

namespace fallout_gamebryo {
bool report_config(LogSink log,
    std::string_view name,
    ConfigStatus status,
    const ConfigError& error) {
    switch (status) {
    case ConfigStatus::invalid:
    case ConfigStatus::io_error:
        if (error.line != 0U) {
            log(std::format("initialization skipped. {}:{} {}", name, error.line, error.message));
        } else {
            log(std::format("initialization skipped. {} {}", name, error.message));
        }
        return false;
    case ConfigStatus::missing:
        log(std::format("{} is missing. Using built-in defaults", name));
        break;
    case ConfigStatus::loaded:
        break;
    }
    return true;
}

void report_audio_haptics(LogSink log, std::string_view name, AudioHapticLoadResult audio) {
    switch (audio.override_status) {
    case AudioHapticOverrideStatus::loaded:
        log(std::format("loaded audio haptic overrides from {}", name));
        break;
    case AudioHapticOverrideStatus::invalid:
        log(std::format("{} failed bank validation", name));
        break;
    case AudioHapticOverrideStatus::wrong_game:
        log(std::format("{} targets a different game", name));
        break;
    case AudioHapticOverrideStatus::io_error:
        log(std::format("could not read {}", name));
        break;
    case AudioHapticOverrideStatus::not_found:
        break;
    }
    if (audio.loaded_profiles != 0U) {
        log(std::format("{} audio haptic profiles available", audio.loaded_profiles));
    }
}

void log_hit_sample(LogSink log,
    const NativeSignal& signal,
    const HitDetails& hit,
    std::uint64_t frame,
    MonoTime captured_at) noexcept {
    try {
        const auto time =
            std::chrono::duration_cast<std::chrono::milliseconds>(captured_at.time_since_epoch());
        log(std::format("hit frame={} ms={} source={:08X} target={:08X} weapon={:08X} "
                        "flags={:08X} hit-location={} health-damage={} limb-damage={} block-dt={} "
                        "contact={:08X} outcome={}",
            frame,
            time.count(),
            signal.source,
            signal.target,
            hit.weapon,
            hit.flags,
            hit.hit_location,
            hit.health_dmg,
            hit.limb_dmg,
            hit.block_dt_mod,
            signal.hit_reference,
            static_cast<std::uint32_t>(signal.hit_outcome)));
    } catch (...) {
        log("hit diagnostics could not be formatted");
    }
}

void log_native_event(LogSink log, EventKind kind) noexcept {
    switch (kind) {
    case EventKind::shot:
        log("native event delivered: shot");
        break;
    case EventKind::dry_fire:
        log("native event delivered: dry-fire");
        break;
    case EventKind::melee_swing:
        log("native event delivered: melee-swing");
        break;
    case EventKind::hit:
        log("native event delivered: hit");
        break;
    case EventKind::explosion:
        log("native event delivered: explosion");
        break;
    case EventKind::explosion_dealt:
        log("native event delivered: explosion-dealt");
        break;
    case EventKind::thrown:
        log("native event delivered: thrown");
        break;
    case EventKind::vats_select:
        log("native event delivered: vats-select");
        break;
    case EventKind::vats_accept:
        log("native event delivered: vats-accept");
        break;
    case EventKind::aid:
        log("native event delivered: aid");
        break;
    case EventKind::equip:
        log("native event delivered: equip");
        break;
    case EventKind::repair:
        log("native event delivered: repair");
        break;
    case EventKind::craft:
        log("native event delivered: craft");
        break;
    case EventKind::pick_lock:
        log("native event delivered: lockpick-open");
        break;
    case EventKind::break_lockpick:
        log("native event delivered: lockpick-broken");
        break;
    case EventKind::terminal_success:
        log("native event delivered: terminal-hacked");
        break;
    case EventKind::terminal_failure:
        log("native event delivered: terminal-lockout");
        break;
    case EventKind::progress:
        log("native event delivered: progress");
        break;
    }
}

namespace {
void log_player_reaction(LogSink log,
    const ReactionState& state,
    const Observation& observation) noexcept {
    try {
        const auto time = std::chrono::duration_cast<std::chrono::milliseconds>(
            observation.at.time_since_epoch());
        log(std::format("reaction frame={} ms={} knocked-state={} animation-action={} decoded={}",
            observation.frame,
            time.count(),
            state.knocked_state,
            state.animation_action,
            observation.reaction ? static_cast<std::int32_t>(*observation.reaction) : -1));
    } catch (...) {
        log("reaction diagnostics could not be formatted");
    }
}

void log_stealth_change(LogSink log,
    const Observation& observation,
    const std::optional<Observation>& previous) noexcept {
    const auto score = observation.stealth ? observation.stealth->detection_score : -1;
    const auto previous_score =
        previous && previous->stealth ? previous->stealth->detection_score : -1;
    if (score == previous_score) {
        return;
    }
    try {
        log(std::format("player detection frame={} state={}", observation.frame, score));
    } catch (...) {
        log("player detection diagnostics could not be formatted");
    }
}
} // namespace

void log_observation(LogSink log,
    const Observation& observation,
    const std::optional<Observation>& previous,
    const std::optional<ReactionState>& reaction) noexcept {
    log_stealth_change(log, observation, previous);
    if (reaction &&
        (observation.mode == Mode::gameplay || observation.mode == Mode::vats_playback) &&
        (!previous || previous->mode != observation.mode ||
            previous->reaction != observation.reaction)) {
        log_player_reaction(log, *reaction, observation);
    }
}

void log_delivery(LogSink log,
    bool detailed,
    inputnext::adapters::DeliveryDiagnostics diagnostics) noexcept {
    if (detailed) {
        try {
            const auto* route =
                diagnostics.accepted_body_route == INPUT_NEXT_EFFECTS_BODY_EFFECTIVE_HD ? "hd"
                                                                                        : "classic";
            log(std::format("controller output status={} body_owner={} body_route={} fallback={}",
                diagnostics.last_status,
                diagnostics.body_owner_present,
                route,
                diagnostics.body_fallback_reason));
            return;
        } catch (...) {
            log("controller output diagnostic formatting failed");
        }
    }
    log(diagnostics.body_owner_present ? "controller effect output active"
                                       : "controller effect output status changed");
}

} // namespace fallout_gamebryo
