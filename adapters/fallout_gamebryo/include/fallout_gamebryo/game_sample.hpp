#pragma once

#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <cstdint>
#include <initializer_list>
#include <optional>

namespace fallout_gamebryo {
enum class PlayerAnimation : std::uint8_t { other, melee_attack, special_idle, throw_release };

struct GameSample {
    Observation observation;
    std::optional<VatsSelection> vats_selection{std::nullopt};
    std::optional<ReactionState> raw_reaction{std::nullopt};
    PlayerAnimation animation{PlayerAnimation::other};
    bool sneaking{};
};

[[nodiscard]] std::optional<float> radiation_fraction(float dose) noexcept;
// A positive rate means exposure. An invalid rate makes the whole reading unknown.
[[nodiscard]] std::optional<std::uint32_t> radiation_sources(
    std::initializer_list<float> rates) noexcept;

[[nodiscard]] GameSample make_game_sample(ObservationFacts facts,
    const ModeSample& context,
    PlayerAnimation animation,
    std::optional<ReactionState> reaction,
    std::uint32_t movement_flags) noexcept;
} // namespace fallout_gamebryo
