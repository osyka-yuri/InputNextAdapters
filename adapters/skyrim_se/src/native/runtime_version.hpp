#pragma once

#include <algorithm>
#include <array>
#include <compare>
#include <cstdint>

namespace skyrim_adapter::native {

struct GameVersion {
    std::uint16_t major{};
    std::uint16_t minor{};
    std::uint16_t patch{};
    std::uint16_t build{};

    [[nodiscard]] constexpr auto operator<=>(const GameVersion&) const noexcept = default;
};

inline constexpr std::array supported_runtime_versions{
    // Steam
    GameVersion{.major = 1U, .minor = 5U, .patch = 97U, .build = 0U},
    GameVersion{.major = 1U, .minor = 6U, .patch = 1170U, .build = 0U},
    GameVersion{.major = 1U, .minor = 6U, .patch = 1179U, .build = 0U},
    GameVersion{.major = 1U, .minor = 7U, .patch = 104U, .build = 0U},
    // GOG
    GameVersion{.major = 1U, .minor = 6U, .patch = 659U, .build = 1U},
    GameVersion{.major = 1U, .minor = 6U, .patch = 1170U, .build = 1U},
    GameVersion{.major = 1U, .minor = 6U, .patch = 1179U, .build = 1U},
    // Epic Games Store
    GameVersion{.major = 1U, .minor = 6U, .patch = 678U, .build = 2U},
};

[[nodiscard]] constexpr bool is_supported_runtime(GameVersion version) noexcept {
    return std::ranges::find(supported_runtime_versions, version) !=
           supported_runtime_versions.end();
}

} // namespace skyrim_adapter::native
