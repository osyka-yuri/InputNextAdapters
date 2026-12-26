#include <fallout_gamebryo/native_runtime.hpp>

#include <fallout_gamebryo/diagnostics.hpp>
#include <fallout_gamebryo/settings.hpp>
#include <fallout_gamebryo/worker.hpp>
#include <inputnext_adapters/audio_haptics.hpp>
#include <inputnext_adapters/output.hpp>

#include <Windows.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace fallout_gamebryo {
bool load_native_settings(const std::filesystem::path& directory,
    std::string_view plugin_name,
    inputnext::adapters::AudioHapticGame game,
    Settings& settings,
    LogSink log) {
    const auto name = std::string{plugin_name} + ".ini";
    const auto path = directory / name;
    ConfigError error{};
    const auto status = read_config(path, settings, &error);
    if (!report_config(log, name, status, error)) {
        return false;
    }
    if (!settings.enabled) {
        log("plugin disabled by configuration");
        return false;
    }
    const auto audio = load_audio_haptics(path, settings, game);
    report_audio_haptics(log, std::string{plugin_name} + ".audiohaptics", audio);
    return true;
}

bool foreground_process() noexcept {
    auto* const window = GetForegroundWindow();
    if (window == nullptr) {
        return false;
    }
    DWORD process_id{};
    GetWindowThreadProcessId(window, &process_id);
    return process_id == GetCurrentProcessId();
}

std::uint32_t current_thread_id() noexcept {
    return GetCurrentThreadId();
}

std::unique_ptr<EffectWorker> start_native_worker(inputnext::adapters::RuntimeOutput& output,
    const std::filesystem::path& game_directory,
    const Settings& settings,
    LogSink log) {
    if (!output.start(game_directory / L"inputnext_runtime.dll")) {
        log("initialization skipped because inputnext_runtime.dll failed ABI validation");
        return nullptr;
    }
    auto worker = std::make_unique<EffectWorker>(output,
        settings,
        WorkerCallbacks{.foreground = foreground_process, .log = log});
    if (!worker->start()) {
        log("initialization skipped because the output worker could not start");
        return nullptr;
    }
    return worker;
}
} // namespace fallout_gamebryo
