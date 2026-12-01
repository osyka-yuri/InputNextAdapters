#pragma once

#include "native/runtime_profile.hpp"

#include <RE/B/BSAnimationGraphEvent.h>
#include <RE/B/BSTEvent.h>
#include <RE/P/PlayerCharacter.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace fallout4_adapter::native {
struct AnimationRuntimeLayout {
    std::uintptr_t acquire_rva{};
    std::uintptr_t release_rva{};
    std::uintptr_t source_rva{};
};

inline constexpr AnimationRuntimeLayout og_animation_runtime_layout{
    .acquire_rva = 0x431163U,
    .release_rva = 0x43116FU,
    .source_rva = 0x432238U,
};

inline constexpr AnimationRuntimeLayout ae_animation_runtime_layout{
    .acquire_rva = 0x528E47U,
    .release_rva = 0x528E53U,
    .source_rva = 0x5292BAU,
};

[[nodiscard]] constexpr const AnimationRuntimeLayout* animation_runtime_layout(
    GameRuntime runtime) noexcept {
    switch (runtime) {
    case GameRuntime::og_1_10_163:
        return &og_animation_runtime_layout;
    case GameRuntime::ae_1_11_240:
        return &ae_animation_runtime_layout;
    }
    return nullptr;
}

class AnimationGraphReference final {
public:
    AnimationGraphReference() noexcept = default;
    ~AnimationGraphReference();

    AnimationGraphReference(const AnimationGraphReference&) = delete;
    AnimationGraphReference& operator=(const AnimationGraphReference&) = delete;
    AnimationGraphReference(AnimationGraphReference&& other) noexcept;
    AnimationGraphReference& operator=(AnimationGraphReference&& other) noexcept;

    [[nodiscard]] RE::BShkbAnimationGraph* get() const noexcept { return graph_; }

    [[nodiscard]] explicit operator bool() const noexcept { return graph_ != nullptr; }

private:
    friend class AnimationSubscription;

    explicit AnimationGraphReference(RE::BShkbAnimationGraph* graph) noexcept : graph_(graph) {}

    void reset() noexcept;

    RE::BShkbAnimationGraph* graph_{};
};

class AnimationSubscription final {
public:
    using Event = RE::BSAnimationGraphEvent;
    using Source = RE::BSTEventSource<Event>;

    explicit AnimationSubscription(RE::BSTEventSink<Event>* sink) noexcept : sink_(sink) {}

    ~AnimationSubscription() = default;

    AnimationSubscription(const AnimationSubscription&) = delete;
    AnimationSubscription& operator=(const AnimationSubscription&) = delete;
    AnimationSubscription(AnimationSubscription&&) = delete;
    AnimationSubscription& operator=(AnimationSubscription&&) = delete;

    // Game-thread only. `player` is borrowed for this call and is never retained.
    [[nodiscard]] bool refresh(RE::PlayerCharacter* player, bool enabled);

    // Safe from any thread: callbacks stop being admitted immediately.
    void deactivate() noexcept { active_source_.store(nullptr, std::memory_order_release); }

    // Game-thread only. Failure retains the graph reference for a later retry.
    [[nodiscard]] bool detach() noexcept;

    [[nodiscard]] bool accepts(const Source* source) const noexcept {
        return (source != nullptr) && active_source_.load(std::memory_order_acquire) == source;
    }

    [[nodiscard]] bool active() const noexcept {
        return active_source_.load(std::memory_order_acquire) != nullptr;
    }

private:
    RE::BSTEventSink<Event>* sink_{};
    Source* registered_source_{};
    AnimationGraphReference graph_;
    std::atomic<Source*> active_source_;
    bool unregister_failed_{};
};
} // namespace fallout4_adapter::native
