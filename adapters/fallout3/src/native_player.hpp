#pragma once

#include <fallout_gamebryo/game_sample.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>

namespace fallout3_adapter {
struct Actor;
struct LiveProbes;
struct PlayerCharacter;
struct TESObjectWEAP;

[[nodiscard]] const TESObjectWEAP* equipped_weapon(const Actor& actor) noexcept;
[[nodiscard]] fallout_gamebryo::Weapon read_equipped_weapon(const Actor& actor) noexcept;

// Only sample a player with a valid process and virtual table.
[[nodiscard]] fallout_gamebryo::GameSample sample_player(PlayerCharacter& player,
    fallout_gamebryo::ObservationFacts facts,
    const fallout_gamebryo::ModeSample& context,
    LiveProbes* probes) noexcept;
} // namespace fallout3_adapter
