#pragma once

#include <fallout_gamebryo/game_sample.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>
#include <fallout_gamebryo/signals.hpp>
#include <inputnext_adapters/body_program.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace fallout_gamebryo {
class ActionTracker final {
public:
    [[nodiscard]] std::optional<NativeSignal> observe(const Observation& observation,
        PlayerAnimation animation,
        std::optional<VatsSelection> selection) noexcept;

private:
    std::optional<VatsSelection> last_vats_selection_;
    PlayerAnimation last_animation_{PlayerAnimation::other};
    bool in_melee_attack_{};
};

// The worker copies this game-thread batch synchronously on publish.
class EventBatch final {
public:
    [[nodiscard]] bool append(const Event& event) noexcept;

    [[nodiscard]] std::span<const Event> events() const noexcept {
        return std::span{events_}.first(count_);
    }

    void clear() noexcept { count_ = 0U; }

private:
    std::array<Event, event_capacity> events_{};
    std::size_t count_{};
};

class FrameCapture final {
public:
    [[nodiscard]] std::uint64_t epoch() const noexcept { return epoch_; }

    [[nodiscard]] std::uint64_t frame() const noexcept { return frame_; }

    [[nodiscard]] const std::optional<Observation>& last() const noexcept { return last_; }

    [[nodiscard]] ObservationFacts
    begin_frame(MonoTime sampled_at, TriggerSide attack, TriggerSide aim, bool focused) noexcept;
    void apply_landing(Observation& observation, PlayerAnimation animation) noexcept;
    [[nodiscard]] bool commit(const Observation& observation) noexcept;
    [[nodiscard]] bool can_dry_fire() const noexcept;
    [[nodiscard]] std::optional<NativeSignal> dry_fire(std::uint32_t player,
        std::uint32_t weapon) const noexcept;

    // Both shared actions and game-specific signals carry the same frame context.
    template <typename Signal>
    [[nodiscard]] bool
    stamp(Signal& signal, MonoTime sampled_at, std::uint64_t frame) const noexcept {
        if (!last_ || !last_->focused || !last_->alive) {
            return false;
        }
        signal.at = sampled_at;
        signal.epoch = epoch_;
        signal.frame = frame;
        if (signal.mode == Mode::unavailable) {
            signal.mode = last_->mode;
            signal.menu = last_->menu;
        }
        return true;
    }

    void invalidate() noexcept;

private:
    std::uint64_t epoch_{1};
    std::uint64_t frame_{};
    std::optional<Observation> last_;
    LandingTriggerReadiness landing_;
};
} // namespace fallout_gamebryo
