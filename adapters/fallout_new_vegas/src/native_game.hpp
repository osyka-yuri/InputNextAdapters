#pragma once

#include "nvse_sdk.hpp"

#include <fallout_gamebryo/game_sample.hpp>
#include <fallout_gamebryo/observation.hpp>

#include <cstdint>

namespace fallout_new_vegas {

using fallout_gamebryo::GameSample;

[[nodiscard]] PlayerCharacter* current_player() noexcept;
[[nodiscard]] std::uint32_t form_id(const TESForm* form) noexcept;
[[nodiscard]] GameSample sample_game(fallout_gamebryo::ObservationFacts facts) noexcept;
} // namespace fallout_new_vegas
