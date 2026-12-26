#pragma once

#include <fallout_gamebryo/diagnostics.hpp>
#include <fallout_gamebryo/settings.hpp>
#include <fallout_gamebryo/worker.hpp>
#include <inputnext_adapters/audio_haptics.hpp>
#include <inputnext_adapters/output.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>

namespace fallout_gamebryo {
[[nodiscard]] bool load_native_settings(const std::filesystem::path& directory,
    std::string_view plugin_name,
    inputnext::adapters::AudioHapticGame game,
    Settings& settings,
    LogSink log);
[[nodiscard]] bool foreground_process() noexcept;
[[nodiscard]] std::uint32_t current_thread_id() noexcept;
[[nodiscard]] std::unique_ptr<EffectWorker> start_native_worker(
    inputnext::adapters::RuntimeOutput& output,
    const std::filesystem::path& game_directory,
    const Settings& settings,
    LogSink log);
} // namespace fallout_gamebryo
