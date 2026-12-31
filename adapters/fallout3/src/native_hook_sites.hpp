#pragma once

#include "native_hook_signatures.hpp"

#include "runtime_layout.hpp"

#include <fallout_gamebryo/call_site.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace fallout3_adapter::detail {
using fallout_gamebryo::CallSite;

inline constexpr std::array main_loop_sites{
    CallSite{.start = 0x006EEC80U,
        .call_offset = 6U,
        .target = target_main_loop,
        .expected = sig_main_loop},
};

inline constexpr std::array dry_fire_sites{
    CallSite{.start = 0x00706CACU,
        .call_offset = 23U,
        .target = target_dry_fire,
        .expected = sig_dry_fire},
};

inline constexpr std::array hit_sites{
    CallSite{.start = 0x006F19CCU,
        .call_offset = 8U,
        .target = target_handle_hit,
        .expected = sig_hit_1},
    CallSite{.start = 0x0071E0F4U,
        .call_offset = 8U,
        .target = target_handle_hit,
        .expected = sig_hit_2},
    CallSite{.start = 0x0071E783U,
        .call_offset = 8U,
        .target = target_handle_hit,
        .expected = sig_hit_3},
    CallSite{.start = 0x007CE940U,
        .call_offset = 8U,
        .target = target_handle_hit,
        .expected = sig_hit_5},
    CallSite{.start = 0x007D290FU,
        .call_offset = 8U,
        .target = target_handle_hit,
        .expected = sig_hit_6},
};

inline constexpr std::array explosion_hit_sites{
    CallSite{.start = 0x007BF508U,
        .call_offset = 8U,
        .target = target_handle_hit,
        .expected = sig_hit_4},
};

inline constexpr std::array attack_sites{
    CallSite{.start = 0x0070EA02U,
        .call_offset = 8U,
        .target = target_attack,
        .expected = sig_attack_1},
    CallSite{.start = 0x0071EF6EU,
        .call_offset = 8U,
        .target = target_attack,
        .expected = sig_attack_2},
    CallSite{.start = 0x0077D353U,
        .call_offset = 8U,
        .target = target_attack,
        .expected = sig_attack_3},
};

inline constexpr std::array lockpick_sites{
    CallSite{.start = 0x0065CE9AU,
        .call_offset = 20U,
        .target = target_play_sound,
        .expected = sig_lockpick_break},
};

inline constexpr std::array terminal_sites{
    CallSite{.start = 0x00643DBEU,
        .call_offset = 22U,
        .target = target_terminal_format,
        .expected = sig_terminal_failure},
};

inline constexpr std::array repair_sites{
    CallSite{.start = 0x00674231U,
        .call_offset = 8U,
        .target = target_repair,
        .expected = sig_repair_1},
    CallSite{.start = 0x006742A8U,
        .call_offset = 8U,
        .target = target_repair,
        .expected = sig_repair_2},
};

inline constexpr std::array repair_self_sites{
    CallSite{.start = 0x00673113U,
        .call_offset = 28U,
        .target = target_play_sound,
        .expected = sig_repair_self},
};

inline constexpr std::array equip_sites{
    CallSite{.start = 0x00618BE3U,
        .call_offset = 8U,
        .target = target_equip,
        .expected = sig_equip_1},
    CallSite{.start = 0x0065444CU,
        .call_offset = 8U,
        .target = target_equip,
        .expected = sig_equip_2},
    CallSite{.start = 0x00687F40U,
        .call_offset = 8U,
        .target = target_equip,
        .expected = sig_equip_3},
    CallSite{.start = 0x0068B989U,
        .call_offset = 8U,
        .target = target_equip,
        .expected = sig_equip_4},
    CallSite{.start = 0x0068BA33U,
        .call_offset = 8U,
        .target = target_equip,
        .expected = sig_equip_5},
};

inline constexpr std::array misc_stat_sites{
    CallSite{.start = 0x0055C6CBU,
        .call_offset = 8U,
        .target = target_misc_stat,
        .expected = sig_misc_0},
    CallSite{.start = 0x0064C4FEU,
        .call_offset = 8U,
        .target = target_misc_stat,
        .expected = sig_misc_1},
    CallSite{.start = 0x0065CA16U,
        .call_offset = 13U,
        .target = target_misc_stat,
        .expected = sig_misc_4},
    CallSite{.start = 0x00643CCCU,
        .call_offset = 8U,
        .target = target_misc_stat,
        .expected = sig_misc_5},
    CallSite{.start = 0x00713969U,
        .call_offset = 8U,
        .target = target_misc_stat,
        .expected = sig_misc_aid},
};

inline constexpr std::array look_device_sites{
    CallSite{.start = 0x0077BFE0U,
        .call_offset = 8U,
        .target = target_gamepad_enabled,
        .expected = sig_look_device},
};

inline constexpr std::array update_input_sites{
    CallSite{.start = 0x006198A6U,
        .call_offset = 8U,
        .target = addresses::update_input,
        .expected = sig_update_input_1},
    CallSite{.start = 0x006E2511U,
        .call_offset = 8U,
        .target = addresses::update_input,
        .expected = sig_update_input_2},
    CallSite{.start = 0x006E2550U,
        .call_offset = 8U,
        .target = addresses::update_input,
        .expected = sig_update_input_3},
    CallSite{.start = 0x006E4445U,
        .call_offset = 8U,
        .target = addresses::update_input,
        .expected = sig_update_input_4},
    CallSite{.start = 0x006E49F0U,
        .call_offset = 8U,
        .target = addresses::update_input,
        .expected = sig_update_input_5},
};
} // namespace fallout3_adapter::detail
