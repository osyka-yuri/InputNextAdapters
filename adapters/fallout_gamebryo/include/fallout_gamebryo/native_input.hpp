#pragma once

#include <fallout_gamebryo/input.hpp>

#include <bit>
#include <cstdint>

namespace fallout_gamebryo {
// Only the verified addresses and the native mode setter differ between games.
struct InputAddresses {
    std::uintptr_t globals;
    std::uintptr_t connected;
    std::uintptr_t disabled;
    std::uintptr_t using_gamepad;
    std::uintptr_t current_pad;
    std::uintptr_t previous_pad;
};

[[nodiscard]] inline InputRoute sync_input(const void* input,
    const InputAddresses& addresses,
    bool mouse_aim_available,
    InputRoute previous,
    const auto& gyro_active,
    const auto& set_disabled) noexcept {
    if (input == nullptr || input != *std::bit_cast<const void* const*>(addresses.globals) ||
        *std::bit_cast<const std::uint8_t*>(addresses.connected) == 0U) {
        return {};
    }

    const bool disabled = *std::bit_cast<const std::uint8_t*>(addresses.disabled) != 0U;
    auto& using_gamepad = *std::bit_cast<std::uint8_t*>(addresses.using_gamepad);
    const auto* const raw = static_cast<const std::uint8_t*>(input);
    // A failed XInput poll clears using_gamepad but leaves the old packet in memory.
    // A deliberately disabled pad still gets polled and can switch back on.
    const bool reachable =
        disabled || raw[input_layout::disable_gamepad_offset] != 0U || using_gamepad != 0U;
    const auto snapshot = read_input_snapshot(raw,
        reachable ? std::bit_cast<const void*>(addresses.current_pad) : nullptr,
        reachable ? std::bit_cast<const void*>(addresses.previous_pad) : nullptr);
    const auto route =
        route_input(snapshot, disabled, mouse_aim_available && reachable, gyro_active, previous);
    if (route.disable_gamepad != disabled) {
        if (!set_disabled(route.disable_gamepad)) {
            return {.disable_gamepad = disabled};
        }
        using_gamepad = route.disable_gamepad ? 0U : 1U;
    }
    return route;
}
} // namespace fallout_gamebryo
