#pragma once

#include <cstdint>

namespace fallout3_adapter {
struct LiveProbes {
    std::uint8_t player_5a8{};
    std::uint8_t player_5a9{};
    std::uint32_t proc_level{0xFFFFFFFFU};
    std::uint32_t cc_state{};
    std::int32_t anim_action{-1};
    bool operator==(const LiveProbes&) const = default;
};
} // namespace fallout3_adapter
