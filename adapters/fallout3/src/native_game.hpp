#pragma once

#include <fallout_gamebryo/game_sample.hpp>
#include <fallout_gamebryo/observation.hpp>

#include <cstdint>

namespace fallout3_adapter {
struct LiveProbes;
struct PlayerCharacter;
using fallout_gamebryo::GameSample;

[[nodiscard]] PlayerCharacter* current_player() noexcept;
[[nodiscard]] bool is_menu_visible(std::uint32_t type) noexcept;
[[nodiscard]] bool is_terminal_menu_visible() noexcept;
[[nodiscard]] GameSample sample_game(fallout_gamebryo::ObservationFacts facts,
    LiveProbes* probes = nullptr) noexcept;
} // namespace fallout3_adapter
