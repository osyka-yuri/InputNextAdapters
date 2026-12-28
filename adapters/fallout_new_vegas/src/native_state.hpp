#pragma once

#include "event_reducer.hpp"
#include "nvse_sdk.hpp"

#include <fallout_gamebryo/game_loop.hpp>
#include <fallout_gamebryo/input.hpp>
#include <fallout_gamebryo/settings.hpp>
#include <fallout_gamebryo/worker.hpp>
#include <inputnext_adapters/output.hpp>

#include <memory>

namespace fallout_new_vegas {
class NativeState final {
public:
    static NativeState& instance() noexcept;

    [[nodiscard]] bool load(const NVSEInterface& nvse) noexcept;
    void on_input_update(const void* globals) noexcept;
    [[nodiscard]] bool use_mouse_look() const noexcept;
    void on_dry_fire() noexcept;

private:
    struct ShotEvents {
        bool fire{};
        bool projectile{};

        [[nodiscard]] bool available() const noexcept { return fire && projectile; }
    };

    struct EventSources {
        ShotEvents shots;
        bool misc_stats{};
        bool hit{};
        bool equip{};
        bool lockpick_break{};
        bool terminal_success{};
        bool terminal_failure{};

        [[nodiscard]] bool complete() const noexcept {
            return shots.available() && misc_stats && hit && equip && lockpick_break &&
                   terminal_success && terminal_failure;
        }
    };

    NativeState() noexcept;

    void receive_message(NVSEMessagingInterface::Message* message) noexcept;
    void initialize_after_plugin_load();
    void enqueue_terminal_outcome(bool hacked, void* parameters) noexcept;
    [[nodiscard]] EventSources register_events() noexcept;
    [[nodiscard]] ShotEvents register_shot_events(bool rebind) noexcept;
    static void message_callback(NVSEMessagingInterface::Message* message);
    static void showoff_fire(TESObjectREFR* actor, void* parameters);
    static void showoff_projectile_create(TESObjectREFR* projectile, void* parameters);
    static void game_hit(TESObjectREFR* object, void* parameters);
    static void showoff_misc_stat_change(TESObjectREFR* actor, void* parameters);
    static void game_equip(TESObjectREFR* object, void* parameters);
    static void game_lockpick_broken(TESObjectREFR* object, void* parameters);
    static void game_terminal_hacked(TESObjectREFR* object, void* parameters);
    static void game_terminal_hack_failed(TESObjectREFR* object, void* parameters);

    const NVSEInterface* nvse_{};
    NVSEEventManagerInterface* events_{};
    fallout_gamebryo::Settings settings_;
    inputnext::adapters::RuntimeOutput output_;
    std::unique_ptr<fallout_gamebryo::EffectWorker> worker_;
    EventSources event_sources_;
    fallout_gamebryo::GameLoop<SignalTranslator> loop_;
    fallout_gamebryo::InputRoute input_route_{};
    bool hooks_attempted_{};
    bool prompt_skip_logged_{};
};
} // namespace fallout_new_vegas
