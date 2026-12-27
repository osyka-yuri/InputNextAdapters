#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace fallout_gamebryo {
namespace input_layout {
inline constexpr std::size_t disable_gamepad_offset = 0U;
inline constexpr std::size_t current_keys_offset = 0x18F8U;
inline constexpr std::size_t previous_keys_offset = 0x19F8U;
inline constexpr std::size_t current_mouse_offset = 0x1B24U;
inline constexpr std::size_t previous_mouse_offset = 0x1B38U;
inline constexpr std::size_t key_count = 256U;
inline constexpr std::size_t mouse_button_count = 8U;
inline constexpr std::uint8_t key_down_mask = 0x80U;
inline constexpr std::int32_t left_stick_deadzone = 8000;
inline constexpr std::int32_t right_stick_deadzone = 9000;
inline constexpr std::int32_t look_stick_threshold = 0x21F1;
inline constexpr std::uint8_t trigger_threshold = 30U;
inline constexpr std::int64_t mouse_switch_threshold = 4;
inline constexpr std::int64_t mouse_switch_threshold_pad_active = 16;
} // namespace input_layout

struct MouseStateView {
    std::int32_t delta_x{};
    std::int32_t delta_y{};
    std::int32_t delta_z{};
    std::array<std::uint8_t, input_layout::mouse_button_count> buttons{};
};

struct XInputStateView {
    std::uint32_t packet_number{};
    std::uint16_t buttons{};
    std::uint8_t left_trigger{};
    std::uint8_t right_trigger{};
    std::int16_t left_x{};
    std::int16_t left_y{};
    std::int16_t right_x{};
    std::int16_t right_y{};
};

static_assert(sizeof(MouseStateView) == 0x14U);
static_assert(sizeof(XInputStateView) == 0x10U);

struct InputSnapshot {
    std::span<const std::uint8_t, input_layout::key_count> current_keys;
    std::span<const std::uint8_t, input_layout::key_count> previous_keys;
    MouseStateView current_mouse{};
    MouseStateView previous_mouse{};
    XInputStateView current_pad{};
    XInputStateView previous_pad{};
};

// The caller owns the input memory. A null pad pointer means the game did not expose a
// reachable pad state this poll, so the snapshot uses a neutral pad.
[[nodiscard]] inline InputSnapshot read_input_snapshot(const std::uint8_t* input,
    const void* current_pad,
    const void* previous_pad) noexcept {
    MouseStateView curr_mouse{};
    MouseStateView prev_mouse{};
    XInputStateView curr_pad{};
    XInputStateView prev_pad{};
    std::memcpy(&curr_mouse, input + input_layout::current_mouse_offset, sizeof(curr_mouse));
    std::memcpy(&prev_mouse, input + input_layout::previous_mouse_offset, sizeof(prev_mouse));
    if (current_pad != nullptr) {
        std::memcpy(&curr_pad, current_pad, sizeof(curr_pad));
    }
    if (previous_pad != nullptr) {
        std::memcpy(&prev_pad, previous_pad, sizeof(prev_pad));
    }
    return {.current_keys = std::span<const std::uint8_t, input_layout::key_count>(
                input + input_layout::current_keys_offset,
                input_layout::key_count),
        .previous_keys = std::span<const std::uint8_t, input_layout::key_count>(
            input + input_layout::previous_keys_offset,
            input_layout::key_count),
        .current_mouse = curr_mouse,
        .previous_mouse = prev_mouse,
        .current_pad = curr_pad,
        .previous_pad = prev_pad};
}

struct InputActivity {
    bool kbm_button_or_key_edge{};
    bool kbm_wheel{};
    bool kbm_held{};
    std::int64_t mouse_move_manhattan{};
    bool pad_button_or_trigger_edge{};
    bool pad_stick_active{};
    bool pad_held{};
};

[[nodiscard]] constexpr std::int32_t abs_i16(std::int16_t value) noexcept {
    const auto wide = static_cast<std::int32_t>(value);
    return wide < 0 ? -wide : wide;
}

[[nodiscard]] constexpr std::int64_t abs_i32(std::int32_t value) noexcept {
    const auto wide = static_cast<std::int64_t>(value);
    return wide < 0 ? -wide : wide;
}

[[nodiscard]] inline InputActivity classify_input_activity(const InputSnapshot& snapshot) noexcept {
    InputActivity activity{};
    for (std::size_t i = 0U; i < input_layout::key_count; ++i) {
        const bool curr = (snapshot.current_keys[i] & input_layout::key_down_mask) != 0U;
        const bool prev = (snapshot.previous_keys[i] & input_layout::key_down_mask) != 0U;
        if (curr) {
            activity.kbm_held = true;
            if (!prev) {
                activity.kbm_button_or_key_edge = true;
            }
        }
    }
    for (std::size_t i = 0U; i < input_layout::mouse_button_count; ++i) {
        const bool curr = (snapshot.current_mouse.buttons[i] & input_layout::key_down_mask) != 0U;
        const bool prev = (snapshot.previous_mouse.buttons[i] & input_layout::key_down_mask) != 0U;
        if (curr) {
            activity.kbm_held = true;
            if (!prev) {
                activity.kbm_button_or_key_edge = true;
            }
        }
    }
    activity.kbm_wheel = snapshot.current_mouse.delta_z != 0;
    activity.mouse_move_manhattan =
        abs_i32(snapshot.current_mouse.delta_x) + abs_i32(snapshot.current_mouse.delta_y);

    const bool curr_lt = snapshot.current_pad.left_trigger > input_layout::trigger_threshold;
    const bool prev_lt = snapshot.previous_pad.left_trigger > input_layout::trigger_threshold;
    const bool curr_rt = snapshot.current_pad.right_trigger > input_layout::trigger_threshold;
    const bool prev_rt = snapshot.previous_pad.right_trigger > input_layout::trigger_threshold;
    const std::uint32_t new_pad_buttons =
        static_cast<std::uint32_t>(snapshot.current_pad.buttons) &
        ~static_cast<std::uint32_t>(snapshot.previous_pad.buttons);
    activity.pad_button_or_trigger_edge =
        new_pad_buttons != 0U || (curr_lt && !prev_lt) || (curr_rt && !prev_rt);
    activity.pad_held = snapshot.current_pad.buttons != 0U || curr_lt || curr_rt;
    activity.pad_stick_active =
        abs_i16(snapshot.current_pad.left_x) > input_layout::left_stick_deadzone ||
        abs_i16(snapshot.current_pad.left_y) > input_layout::left_stick_deadzone ||
        abs_i16(snapshot.current_pad.right_x) > input_layout::right_stick_deadzone ||
        abs_i16(snapshot.current_pad.right_y) > input_layout::right_stick_deadzone;
    return activity;
}

// Returns true when Fallout's controller-disabled flag should select keyboard and mouse.
[[nodiscard]] constexpr bool choose_disable_gamepad(bool currently_disabled,
    bool controller_connected,
    const InputActivity& activity) noexcept {
    if (!controller_connected) {
        return currently_disabled;
    }
    const bool pad_engaged = activity.pad_held || activity.pad_stick_active;
    const bool kbm_active =
        activity.kbm_held || activity.kbm_wheel || activity.mouse_move_manhattan >= 1;
    const auto move_threshold = pad_engaged ? input_layout::mouse_switch_threshold_pad_active
                                            : input_layout::mouse_switch_threshold;
    const bool kbm_switch = activity.kbm_button_or_key_edge || activity.kbm_wheel ||
                            activity.mouse_move_manhattan >= move_threshold;

    if (!currently_disabled) {
        if (activity.pad_button_or_trigger_edge) {
            return false;
        }
        if (kbm_switch || (activity.kbm_held && !pad_engaged)) {
            return true;
        }
        return false;
    }

    if (activity.kbm_button_or_key_edge) {
        return true;
    }
    if (activity.pad_button_or_trigger_edge || (pad_engaged && !kbm_active)) {
        return false;
    }
    return true;
}

struct InputRoute {
    bool disable_gamepad{};
    bool mouse_look{};
    bool gyro_motion{};
};

// Resolve both decisions from the same poll. Gyro activation uses the physical controller,
// so its activation button may be absent from the remapped XInput state.
[[nodiscard]] inline InputRoute route_input(const InputSnapshot& snapshot,
    bool currently_disabled,
    bool mouse_aim_available,
    const auto& gyro_active,
    InputRoute previous = {}) noexcept {
    const auto activity = classify_input_activity(snapshot);
    const bool moving = activity.mouse_move_manhattan != 0;
    const bool holding_key_in_gamepad_mode = activity.kbm_held && !currently_disabled;
    if (mouse_aim_available && (moving || holding_key_in_gamepad_mode) && !activity.kbm_wheel &&
        !activity.kbm_button_or_key_edge) {
        const bool active = gyro_active();
        // DirectInput can report the previous movement once after gyro deactivation.
        if (active || (moving && !currently_disabled && previous.gyro_motion)) {
            const auto& pad = snapshot.current_pad;
            return {.mouse_look = moving &&
                                  abs_i16(pad.right_x) < input_layout::look_stick_threshold &&
                                  abs_i16(pad.right_y) < input_layout::look_stick_threshold,
                .gyro_motion = active && moving};
        }
    }
    return {.disable_gamepad = choose_disable_gamepad(currently_disabled, true, activity)};
}
} // namespace fallout_gamebryo
