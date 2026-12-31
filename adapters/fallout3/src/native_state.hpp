#pragma once

#include "event_reducer.hpp"
#include "fose_sdk.hpp"
#include "live_probes.hpp"

#include <fallout_gamebryo/game_loop.hpp>
#include <fallout_gamebryo/input.hpp>
#include <fallout_gamebryo/settings.hpp>
#include <fallout_gamebryo/worker.hpp>
#include <inputnext_adapters/output.hpp>

#include <cstdint>
#include <memory>
#include <optional>

namespace fallout3_adapter {
struct Actor;
struct ActorHitData;
struct TESForm;

class NativeState final {
public:
    static NativeState& instance() noexcept;

    [[nodiscard]] bool load(const FOSEInterface& fose) noexcept;
    void on_input_update(const void* input) noexcept;
    [[nodiscard]] bool use_mouse_look() const noexcept;
    void on_main_loop() noexcept;
    void on_dry_fire() noexcept;
    void on_hit(Actor* target, const ActorHitData& hit, bool is_explosion = false) noexcept;
    void on_attack(Actor* actor, std::uint32_t anim_group, bool succeeded) noexcept;
    void on_lockpick_broken() noexcept;
    void on_terminal_failure() noexcept;
    void on_repair(Actor* actor, TESForm* item) noexcept;
    void on_equip(Actor* actor, TESForm* item) noexcept;
    void on_misc_stat(std::int32_t stat_id, std::int32_t delta) noexcept;

private:
    NativeState() noexcept;

    void receive_message(FOSEMessagingInterface::Message* message) noexcept;
    void initialize_after_plugin_load();
    static void message_callback(FOSEMessagingInterface::Message* message);

    const FOSEInterface* fose_{};
    fallout_gamebryo::Settings settings_;
    inputnext::adapters::RuntimeOutput output_;
    std::unique_ptr<fallout_gamebryo::EffectWorker> worker_;
    fallout_gamebryo::GameLoop<SignalTranslator> loop_;
    std::optional<LiveProbes> last_probes_;
    bool initialization_attempted_{};
    bool registered_{};
    bool mouse_aim_installed_{};
    fallout_gamebryo::InputRoute input_route_{};
};
} // namespace fallout3_adapter
