#pragma once

#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/settings.hpp>
#include <fallout_gamebryo/signals.hpp>
#include <inputnext_adapters/output_session.hpp>

#include <cstdint>
#include <optional>
#include <string_view>

namespace fallout_gamebryo {
using LogSink = void (*)(std::string_view message) noexcept;

[[nodiscard]] bool
report_config(LogSink log, std::string_view name, ConfigStatus status, const ConfigError& error);
void report_audio_haptics(LogSink log, std::string_view name, AudioHapticLoadResult audio);

struct HitDetails {
    std::uint32_t weapon{};
    std::uint32_t flags{};
    std::int32_t hit_location{};
    float health_dmg{};
    float limb_dmg{};
    float block_dt_mod{};
};

void log_hit_sample(LogSink log,
    const NativeSignal& signal,
    const HitDetails& hit,
    std::uint64_t frame,
    MonoTime captured_at) noexcept;
void log_native_event(LogSink log, EventKind kind) noexcept;
void log_observation(LogSink log,
    const Observation& observation,
    const std::optional<Observation>& previous,
    const std::optional<ReactionState>& reaction) noexcept;
void log_delivery(LogSink log,
    bool detailed,
    inputnext::adapters::DeliveryDiagnostics diagnostics) noexcept;
} // namespace fallout_gamebryo
