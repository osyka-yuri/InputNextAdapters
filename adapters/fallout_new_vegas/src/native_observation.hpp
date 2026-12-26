#pragma once

#include <cstdint>

namespace fallout_new_vegas {
// New Vegas also has three actions for weapons loaded one round at a time.
// xNVSE 6.4.9 names only the ordinary reload. See kNVSE's game_types.h.
[[nodiscard]] constexpr bool is_reload_action(std::int32_t action) noexcept {
    constexpr auto reload = 0x09;
    constexpr auto loop_start = 0x0F;
    constexpr auto loop_end = 0x10;
    constexpr auto loop = 0x11;
    return action == reload || action == loop_start || action == loop || action == loop_end;
}

} // namespace fallout_new_vegas
