#include "native_state.hpp"

#include "ammo_spend.hpp"
#include "diagnostics.hpp"
#include "fose_sdk.hpp"
#include "live_probes.hpp"
#include "native_game.hpp"
#include "native_hooks.hpp"
#include "native_input_hooks.hpp"
#include "runtime_layout.hpp"
#include "stealth_detection.hpp"

#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/native_runtime.hpp>
#include <fallout_gamebryo/observation.hpp>
#include <fallout_gamebryo/settings.hpp>
#include <inputnext_adapters/audio_haptics.hpp>

#include <Windows.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <new> // IWYU pragma: keep
#include <optional>

namespace fallout3_adapter {
NativeState::NativeState() noexcept
    : loop_(log, [] noexcept { return form_id(current_player()); }) {
}

NativeState& NativeState::instance() noexcept {
    // FOSE keeps callbacks for the process lifetime. DLL detach must never join the worker.
    alignas(NativeState) static std::array<std::byte, sizeof(NativeState)> storage;
    static auto* const state = new (storage.data()) NativeState{};
    return *state;
}

bool NativeState::load(const FOSEInterface& fose) noexcept {
    const auto handle = fose.GetPluginHandle();
    if (handle == static_cast<PluginHandle>(kPluginHandle_Invalid)) {
        return false;
    }
    const auto* messaging =
        static_cast<FOSEMessagingInterface*>(fose.QueryInterface(kInterface_Messaging));
    if (messaging == nullptr || messaging->version < FOSEMessagingInterface::kVersion ||
        messaging->RegisterListener == nullptr) {
        return false;
    }
    if (registered_) {
        return true;
    }
    fose_ = &fose;
    registered_ = messaging->RegisterListener(handle, "FOSE", &NativeState::message_callback);
    return registered_;
}

void NativeState::message_callback(FOSEMessagingInterface::Message* message) {
    NativeState::instance().receive_message(message);
}

void NativeState::receive_message(FOSEMessagingInterface::Message* message) noexcept {
    if (message == nullptr || loop_.stopping()) {
        return;
    }
    switch (message->type) {
    case FOSEMessagingInterface::kMessage_PostPostLoad:
        try {
            initialize_after_plugin_load();
        } catch (...) {
            log("initialization stopped after an exception while reading settings or starting "
                "output");
        }
        break;
    case FOSEMessagingInterface::kMessage_LoadGame:
    case FOSEMessagingInterface::kMessage_PreLoadGame:
    case FOSEMessagingInterface::kMessage_PostLoadGame:
    case FOSEMessagingInterface::kMessage_NewGame:
    case FOSEMessagingInterface::kMessage_ExitToMainMenu:
        loop_.request_invalidation();
        break;
    case FOSEMessagingInterface::kMessage_ExitGame:
    case FOSEMessagingInterface::kMessage_ExitGame_Console:
        loop_.request_stop();
        break;
    default:
        break;
    }
}

void NativeState::on_input_update(const void* input) noexcept {
    if (!loop_.active() || !fallout_gamebryo::foreground_process()) {
        input_route_ = {};
        return;
    }
    input_route_ = detail::sync_active_input_device(input,
        mouse_aim_installed_,
        input_route_,
        [this] noexcept { return output_.gyro_aim_active(); });
}

bool NativeState::use_mouse_look() const noexcept {
    return input_route_.mouse_look && loop_.active() && fallout_gamebryo::foreground_process();
}

void NativeState::initialize_after_plugin_load() {
    if (initialization_attempted_) {
        return;
    }
    const char* runtime_directory = fose_->GetRuntimeDirectory();
    if (runtime_directory == nullptr || *runtime_directory == '\0') {
        OutputDebugStringA("InputNext Fallout 3: FOSE returned no game directory.\r\n");
        return;
    }
    initialization_attempted_ = true;
    const std::filesystem::path game_directory{runtime_directory};
    const auto plugin_directory = game_directory / L"Data" / L"FOSE" / L"Plugins";
    initialize_diagnostics(plugin_directory);
    log("InputNextFallout3 0.1.0 loaded through FOSE 1.3 beta 2 on Fallout 3 1.7.0.3");
    if (!fallout_gamebryo::load_native_settings(plugin_directory,
            "InputNextFallout3",
            inputnext::adapters::AudioHapticGame::fallout3,
            settings_,
            log)) {
        return;
    }

    worker_ = fallout_gamebryo::start_native_worker(output_, game_directory, settings_, log);
    if (!worker_) {
        return;
    }

    if (settings_.led.enabled && settings_.led.stealth_enabled) {
        log(loop_.bind_stealth(native_stealth_reader())
                ? "stealth lightbar uses Fallout 3 player detection"
                : "stealth lightbar unavailable: Fallout 3 detection entry point is not mapped");
    }

    const bool allow_switching = settings_.allow_keyboard_mouse_with_gamepad;
    const auto hooks = install_native_hooks(allow_switching);
    mouse_aim_installed_ = hooks.mouse_aim;
    if (!hooks.main_loop) {
        worker_->request_stop();
        worker_.reset();
        log("gameplay observation inactive because MainGameLoop hook failed");
        return;
    }
    loop_.activate(*worker_, settings_);
    log(hooks.all_requested(allow_switching)
            ? "gameplay observation active with all native hooks"
            : "gameplay observation active with limited native hooks");
}

void NativeState::on_main_loop() noexcept {
    std::optional<LiveProbes> probes;
    loop_.run_frame(
        [&](fallout_gamebryo::ObservationFacts facts) noexcept {
            return sample_game(facts, settings_.diagnostics ? &probes.emplace() : nullptr);
        },
        [&](const fallout_gamebryo::Observation& current,
            const std::optional<fallout_gamebryo::Observation>& previous,
            bool interrupted) noexcept {
            if (probes) {
                if (!previous) {
                    last_probes_.reset();
                }
                log_live_probes(current, *probes, previous, last_probes_);
                last_probes_ = probes;
            }
            if (interrupted) {
                return;
            }
            if (const auto spent = ammo_spend(current, previous)) {
                if (probes) {
                    log_ammo_probe(current.frame, current.weapon.id, spent->before, spent->after);
                }
                loop_.enqueue(spent->signal, current.at);
            }
        });
}

} // namespace fallout3_adapter
