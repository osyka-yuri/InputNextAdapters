#pragma once

#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>

#include <cstdint>

namespace fallout_gamebryo {
// Menu IDs shared by Fallout 3 and New Vegas. Each adapter supplies its additional menu.
namespace menu_type {
inline constexpr std::uint32_t inventory = 0x3EAU;
inline constexpr std::uint32_t loading = 0x3EFU;
inline constexpr std::uint32_t container = 0x3F0U;
inline constexpr std::uint32_t start = 0x3F5U;
inline constexpr std::uint32_t lockpick = 0x3F6U;
inline constexpr std::uint32_t repair = 0x40BU;
inline constexpr std::uint32_t hacking = 0x41FU;
inline constexpr std::uint32_t vats = 0x420U;
inline constexpr std::uint32_t computers = 0x421U;
} // namespace menu_type

struct MenuEntry {
    std::uint32_t id;
    Menu menu;
};

// Query in priority order. The game-specific active-menu fallback can touch a UI singleton.
template <typename IsVisible, typename InMenuMode>
[[nodiscard]] ModeSample observe_mode(std::uint32_t camera_mode,
    MenuEntry extra,
    IsVisible visible,
    InMenuMode in_menu_mode) noexcept {
    if (visible(menu_type::start) || visible(menu_type::loading)) {
        return {.mode = Mode::unavailable, .menu = Menu::other};
    }
    if (const auto vats = decode_vats(camera_mode, visible(menu_type::vats))) {
        return *vats;
    }
    if (visible(menu_type::lockpick)) {
        return {.mode = Mode::menu, .menu = Menu::lockpick};
    }
    if (visible(menu_type::computers) || visible(menu_type::hacking)) {
        return {.mode = Mode::menu, .menu = Menu::terminal};
    }
    if (visible(menu_type::repair)) {
        return {.mode = Mode::menu, .menu = Menu::repair};
    }
    if (visible(extra.id)) {
        return {.mode = Mode::menu, .menu = extra.menu};
    }
    if (visible(menu_type::container)) {
        return {.mode = Mode::menu, .menu = Menu::container};
    }
    if (visible(menu_type::inventory)) {
        return {.mode = Mode::menu, .menu = Menu::inventory};
    }
    return in_menu_mode() ? ModeSample{.mode = Mode::menu, .menu = Menu::other}
                          : ModeSample{.mode = Mode::gameplay};
}
} // namespace fallout_gamebryo
