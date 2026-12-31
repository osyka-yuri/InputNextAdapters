#pragma once

#include "live_probes.hpp"

#include <fallout_gamebryo/model.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

namespace fallout3_adapter {

void initialize_diagnostics(const std::filesystem::path& directory);
void log(std::string_view message) noexcept;
void log_attack_probe(std::uint64_t frame,
    std::uint32_t anim_group,
    std::uint32_t weapon_id,
    std::int32_t loaded_ammo,
    bool succeeded) noexcept;
void log_ammo_probe(std::uint64_t frame,
    std::uint32_t weapon_id,
    std::uint32_t before,
    std::uint32_t after) noexcept;
void log_live_probes(const fallout_gamebryo::Observation& current,
    const LiveProbes& probes,
    const std::optional<fallout_gamebryo::Observation>& previous,
    const std::optional<LiveProbes>& previous_probes) noexcept;
} // namespace fallout3_adapter
