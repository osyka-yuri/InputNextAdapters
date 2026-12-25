#include <fallout_gamebryo/capture.hpp>

#include <fallout_gamebryo/game_sample.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <cstdint>
#include <optional>
#include <utility>

namespace fallout_gamebryo {
ObservationFacts FrameCapture::begin_frame(MonoTime sampled_at,
    TriggerSide attack,
    TriggerSide aim,
    bool focused) noexcept {
    ++frame_;
    return {.at = sampled_at,
        .epoch = epoch_,
        .frame = frame_,
        .attack_trigger = attack,
        .aim_trigger = aim,
        .focused = focused};
}

void FrameCapture::apply_landing(Observation& observation, PlayerAnimation animation) noexcept {
    landing_.apply(observation, last_, animation == PlayerAnimation::special_idle);
}

bool FrameCapture::commit(const Observation& observation) noexcept {
    if (observation.epoch != epoch_) {
        return false;
    }
    last_ = observation;
    return true;
}

std::optional<NativeSignal> ActionTracker::observe(const Observation& observation,
    PlayerAnimation animation,
    std::optional<VatsSelection> selection) noexcept {
    const auto previous_vats = std::exchange(last_vats_selection_, selection);
    const auto previous_animation = std::exchange(last_animation_, animation);
    const bool melee_active = observation.mode == Mode::gameplay &&
                              animation == PlayerAnimation::melee_attack &&
                              (observation.weapon.kind == WeaponClass::unarmed ||
                                  observation.weapon.kind == WeaponClass::melee);
    const bool was_melee_active = std::exchange(in_melee_attack_, melee_active);
    if (selection && selection != previous_vats) {
        return NativeSignal{.kind = NativeSignalKind::vats_select, .source = observation.player};
    }
    if (previous_vats && observation.mode == Mode::vats_playback) {
        return NativeSignal{.kind = NativeSignalKind::vats_accept, .source = observation.player};
    }
    if (melee_active && !was_melee_active) {
        return NativeSignal{.kind = NativeSignalKind::melee_swing,
            .source = observation.player,
            .form = observation.weapon.id,
            .weapon_class = observation.weapon.kind};
    }
    if (observation.mode == Mode::gameplay && observation.weapon.kind == WeaponClass::thrown &&
        animation == PlayerAnimation::throw_release &&
        previous_animation != PlayerAnimation::throw_release) {
        return NativeSignal{.kind = NativeSignalKind::thrown,
            .source = observation.player,
            .form = observation.weapon.id,
            .weapon_class = observation.weapon.kind};
    }
    return std::nullopt;
}

bool FrameCapture::can_dry_fire() const noexcept {
    return last_ && last_->focused && last_->alive && last_->mode == Mode::gameplay &&
           last_->weapon.drawn && last_->weapon.id != 0U && is_firearm(last_->weapon.kind);
}

std::optional<NativeSignal> FrameCapture::dry_fire(std::uint32_t player,
    std::uint32_t weapon) const noexcept {
    if (!last_ || !can_dry_fire() || weapon != last_->weapon.id || player == 0U ||
        player != last_->player) {
        return std::nullopt;
    }
    return NativeSignal{.kind = NativeSignalKind::dry_fire,
        .source = player,
        .form = weapon,
        .weapon_class = last_->weapon.kind};
}

bool EventBatch::append(const Event& event) noexcept {
    if (count_ == events_.size()) {
        return false;
    }
    events_[count_++] = event;
    return true;
}

void FrameCapture::invalidate() noexcept {
    ++epoch_;
    last_.reset();
    landing_ = {};
}
} // namespace fallout_gamebryo
