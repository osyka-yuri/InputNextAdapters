#pragma once

#include <fallout_gamebryo/capture.hpp>
#include <fallout_gamebryo/diagnostics.hpp>
#include <fallout_gamebryo/game_sample.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/native_runtime.hpp>
#include <fallout_gamebryo/observation.hpp>
#include <fallout_gamebryo/settings.hpp>
#include <fallout_gamebryo/stealth_detection.hpp>
#include <fallout_gamebryo/worker.hpp>
#include <inputnext_adapters/body_program.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>

namespace fallout_gamebryo {
// Native callbacks may arrive before the first frame or during a change of world.
// Only the thread that owns the main loop can touch the translator and event batch.
template <typename Translator, typename Worker = EffectWorker>
class GameLoop final {
public:
    using PlayerId = std::uint32_t (*)() noexcept;
    using Foreground = bool (*)() noexcept;

    GameLoop(LogSink log, PlayerId read_player, Foreground foreground = foreground_process) noexcept
        : log_(log),
          player_(read_player),
          foreground_(foreground) {}

    void activate(Worker& worker, const Settings& settings) noexcept {
        worker_ = &worker;
        attack_ = settings.attack_trigger;
        aim_ = settings.aim_trigger;
        diagnostics_ = settings.diagnostics;
        translator_.reset(capture_.epoch());
        auto expected = Status::idle;
        if (!status_.compare_exchange_strong(expected, Status::active) &&
            expected == Status::stopped) {
            worker.request_stop();
        }
    }

    [[nodiscard]] bool stopping() const noexcept {
        return status_.load(std::memory_order_acquire) == Status::stopped;
    }

    [[nodiscard]] bool active() const noexcept {
        return status_.load(std::memory_order_acquire) == Status::active;
    }

    void request_stop() noexcept {
        if (status_.exchange(Status::stopped, std::memory_order_acq_rel) == Status::active) {
            worker_->request_stop();
        }
    }

    void request_invalidation() noexcept {
        invalidation_pending_.store(true, std::memory_order_release);
    }

    [[nodiscard]] bool accepting_events() const noexcept {
        const auto owner = owner_.load(std::memory_order_acquire);
        return owner != 0U && owner == current_thread_id() && active() &&
               !invalidation_pending_.load(std::memory_order_acquire);
    }

    [[nodiscard]] const FrameCapture& capture() const noexcept { return capture_; }

    [[nodiscard]] bool bind_stealth(StealthDetection::Reader reader) noexcept {
        return stealth_.bind(reader);
    }

    template <typename ReadEquipment>
    void dry_fire(ReadEquipment read_equipment) noexcept {
        if (!accepting_events() || !capture_.can_dry_fire()) {
            return;
        }
        const auto [player_id, weapon_id] = read_equipment();
        if (const auto signal = capture_.dry_fire(player_id, weapon_id)) {
            enqueue(*signal);
        }
    }

    template <typename Signal>
    void enqueue(Signal signal,
        std::optional<MonoTime> event_time = std::nullopt,
        std::optional<std::uint64_t> event_frame = std::nullopt) noexcept {
        if (!accepting_events()) {
            return;
        }
        const auto captured_at = event_time ? *event_time : std::chrono::steady_clock::now();
        if (!capture_.stamp(signal, captured_at, event_frame.value_or(capture_.frame()))) {
            return;
        }
        const auto event = translator_.translate(signal, player_());
        if (!event) {
            return;
        }
        if (!events_.append(*event)) {
            invalidate(captured_at);
            log_("native event inbox overflow; resetting the active effects session");
            return;
        }
        if (diagnostics_) {
            log_native_event(log_, event->kind);
        }
    }

    template <typename Sampler, typename Inspect = std::nullptr_t>
    void run_frame(Sampler sample_game, Inspect inspect = nullptr) noexcept {
        if (!active() || !on_game_thread()) {
            return;
        }
        const auto sampled_at = std::chrono::steady_clock::now();
        if (invalidation_pending_.exchange(false, std::memory_order_acq_rel)) {
            invalidate(sampled_at);
        }
        translator_.advance(sampled_at);
        GameSample sample =
            sample_game(capture_.begin_frame(sampled_at, attack_, aim_, foreground_()));
        auto& observation = sample.observation;
        if (!current_frame(observation)) {
            return;
        }
        observation.stealth = stealth_.sample(observation, sample.sneaking);
        const bool interrupted = should_cancel_pending_shots(observation, capture_.last());
        if (interrupted) {
            translator_.cancel_pending_shots();
        }
        capture_.apply_landing(observation, sample.animation);
        if constexpr (!std::is_same_v<Inspect, std::nullptr_t>) {
            inspect(observation, capture_.last(), interrupted);
        }
        publish_frame(sample);
    }

private:
    void publish_frame(GameSample& sample) noexcept {
        auto& observation = sample.observation;
        // A signal emitted by the sampler or inspector can overflow the current batch.
        if (!current_frame(observation)) {
            return;
        }
        observation.at = std::chrono::steady_clock::now();
        if (diagnostics_) {
            log_observation(log_, observation, capture_.last(), sample.raw_reaction);
        }
        if (!capture_.commit(observation)) {
            return;
        }
        if (const auto signal =
                actions_.observe(observation, sample.animation, sample.vats_selection)) {
            enqueue(*signal, observation.at);
        }
        if (current_frame(observation)) {
            worker_->publish(observation, events_.events());
            events_.clear();
        }
    }

    [[nodiscard]] bool current_frame(const Observation& observation) const noexcept {
        return observation.epoch == capture_.epoch() && active() &&
               !invalidation_pending_.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool on_game_thread() noexcept {
        const auto thread = current_thread_id();
        std::uint32_t owner{};
        return owner_.compare_exchange_strong(owner,
                   thread,
                   std::memory_order_acq_rel,
                   std::memory_order_acquire) ||
               owner == thread;
    }

    void invalidate(MonoTime now) noexcept {
        capture_.invalidate();
        actions_ = {};
        events_.clear();
        translator_.reset(capture_.epoch());
        worker_->invalidate(now);
    }

    enum class Status : std::uint8_t { idle, active, stopped };

    LogSink log_;
    PlayerId player_;
    Foreground foreground_;
    Worker* worker_{};
    TriggerSide attack_{};
    TriggerSide aim_{};
    bool diagnostics_{};
    Translator translator_;
    FrameCapture capture_;
    ActionTracker actions_;
    EventBatch events_;
    StealthDetection stealth_;
    std::atomic<std::uint32_t> owner_;
    std::atomic<bool> invalidation_pending_;
    std::atomic<Status> status_{Status::idle};
};
} // namespace fallout_gamebryo
