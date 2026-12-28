#include "native_state.hpp"

#include "diagnostics.hpp"
#include "dry_fire_hook.hpp"
#include "native_game.hpp"
#include "native_input.hpp"
#include "stealth_detection.hpp"

#include <fallout_gamebryo/native_runtime.hpp>
#include <fallout_gamebryo/settings.hpp>
#include <inputnext_adapters/audio_haptics.hpp>

#include <nvse/PluginAPI.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <new> // IWYU pragma: keep

namespace fallout_new_vegas {
NativeState::NativeState() noexcept
    : loop_(log, [] noexcept { return form_id(current_player()); }) {
}

NativeState& NativeState::instance() noexcept {
    // xNVSE keeps callbacks for the process lifetime. DLL detach must never join the worker.
    alignas(NativeState) static std::array<std::byte, sizeof(NativeState)> storage;
    static auto* const state = new (storage.data()) NativeState{};
    return *state;
}

bool NativeState::load(const NVSEInterface& nvse) noexcept {
    const auto handle = nvse.GetPluginHandle();
    if (handle == static_cast<PluginHandle>(kPluginHandle_Invalid)) {
        return false;
    }
    const auto* messaging =
        static_cast<NVSEMessagingInterface*>(nvse.QueryInterface(kInterface_Messaging));
    if (!messaging || messaging->version < NVSEMessagingInterface::kVersion ||
        !messaging->RegisterListener) {
        return false;
    }
    nvse_ = &nvse;
    return messaging->RegisterListener(handle, "NVSE", &NativeState::message_callback);
}

void NativeState::message_callback(NVSEMessagingInterface::Message* message) {
    NativeState::instance().receive_message(message);
}

void NativeState::receive_message(NVSEMessagingInterface::Message* message) noexcept {
    if (!message || loop_.stopping()) {
        return;
    }
    switch (message->type) {
    case NVSEMessagingInterface::kMessage_PostPostLoad:
        try {
            initialize_after_plugin_load();
        } catch (...) {
            log("initialization stopped after an exception while reading settings or starting "
                "output");
        }
        break;
    case NVSEMessagingInterface::kMessage_DeferredInit:
        if (loop_.active() && !hooks_attempted_) {
            hooks_attempted_ = true;
            install_dry_fire_hook();
            if (settings_.allow_keyboard_mouse_with_gamepad) {
                install_input_hooks();
            } else {
                log("keyboard and mouse input alongside gamepad disabled by configuration");
            }
        }
        break;
    case NVSEMessagingInterface::kMessage_PreLoadGame:
    case NVSEMessagingInterface::kMessage_ExitToMainMenu:
        input_route_ = {};
        loop_.request_invalidation();
        break;
    case NVSEMessagingInterface::kMessage_NewGame:
    case NVSEMessagingInterface::kMessage_PostLoadGame:
        input_route_ = {};
        loop_.request_invalidation();
        if (loop_.active() && events_) {
            event_sources_.shots = register_shot_events(true);
        }
        break;
    case NVSEMessagingInterface::kMessage_ExitGame:
    case NVSEMessagingInterface::kMessage_ExitGame_Console:
        loop_.request_stop();
        break;
    case NVSEMessagingInterface::kMessage_MainGameLoop:
        loop_.run_frame(sample_game);
        break;
    default:
        break;
    }
}

void NativeState::initialize_after_plugin_load() {
    if (loop_.active()) {
        return;
    }
    const char* runtime_directory = nvse_->GetRuntimeDirectory();
    if (!runtime_directory || *runtime_directory == '\0') {
        log("initialization skipped because xNVSE returned no game directory");
        return;
    }
    const std::filesystem::path game_directory{runtime_directory};
    const auto plugin_directory = game_directory / L"Data" / L"NVSE" / L"Plugins";
    initialize_diagnostics(plugin_directory);
    log("xNVSE load accepted for FalloutNV.exe 1.4.0.525");
    if (!fallout_gamebryo::load_native_settings(plugin_directory,
            "InputNextFalloutNewVegas",
            inputnext::adapters::AudioHapticGame::fallout_new_vegas,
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
                ? "stealth lightbar uses FalloutNV player detection"
                : "stealth lightbar unavailable: FalloutNV detection entry point is not mapped");
    }

    events_ =
        static_cast<NVSEEventManagerInterface*>(nvse_->QueryInterface(kInterface_EventManager));
    if (!events_ || !events_->SetNativeEventHandler || !events_->RemoveNativeEventHandler) {
        events_ = nullptr;
        log("native events unavailable because xNVSE EventManager is incomplete");
    }

    if (events_) {
        event_sources_ = register_events();
    }
    loop_.activate(*worker_, settings_);
    log(event_sources_.complete()
            ? "gameplay observation active with all native event sources"
            : "gameplay observation active with limited native event sources");
}

} // namespace fallout_new_vegas
