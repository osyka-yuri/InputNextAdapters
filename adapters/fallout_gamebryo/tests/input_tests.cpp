#include <fallout_gamebryo/input.hpp>
#include <fallout_gamebryo/native_input.hpp>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <limits>

namespace {
using fallout_gamebryo::choose_disable_gamepad;
using fallout_gamebryo::classify_input_activity;
using fallout_gamebryo::InputSnapshot;
using fallout_gamebryo::MouseStateView;
using fallout_gamebryo::read_input_snapshot;
using fallout_gamebryo::route_input;
using fallout_gamebryo::XInputStateView;
namespace layout = fallout_gamebryo::input_layout;

struct FrameState {
    std::array<std::uint8_t, layout::key_count> curr_keys{};
    std::array<std::uint8_t, layout::key_count> prev_keys{};
    MouseStateView curr_mouse{};
    MouseStateView prev_mouse{};
    XInputStateView curr_pad{};
    XInputStateView prev_pad{};

    [[nodiscard]] InputSnapshot snapshot() const noexcept {
        return {.current_keys = curr_keys,
            .previous_keys = prev_keys,
            .current_mouse = curr_mouse,
            .previous_mouse = prev_mouse,
            .current_pad = curr_pad,
            .previous_pad = prev_pad};
    }
};

TEST_CASE("The shared snapshot reads the Gamebryo keyboard and mouse layout", "[gamebryo][input]") {
    constexpr auto size = layout::previous_mouse_offset + sizeof(MouseStateView);
    std::array<std::uint8_t, size> raw{};
    raw[layout::current_keys_offset + 17U] = layout::key_down_mask;
    raw[layout::previous_keys_offset + 17U] = layout::key_down_mask;
    MouseStateView current_mouse{.delta_x = 32, .delta_y = -9, .delta_z = 120};
    current_mouse.buttons[3U] = layout::key_down_mask;
    const MouseStateView previous_mouse{.delta_x = -4, .delta_y = 5, .delta_z = -120};
    std::memcpy(raw.data() + layout::current_mouse_offset, &current_mouse, sizeof(current_mouse));
    std::memcpy(raw.data() + layout::previous_mouse_offset,
        &previous_mouse,
        sizeof(previous_mouse));
    XInputStateView current_pad{.packet_number = 9U,
        .buttons = 0x1000U,
        .left_trigger = 64U,
        .right_trigger = 3U,
        .left_x = 1234,
        .left_y = -5678,
        .right_x = 42,
        .right_y = -84};
    XInputStateView previous_pad{.packet_number = 8U,
        .buttons = 0x2000U,
        .left_trigger = 60U,
        .right_trigger = 2U,
        .left_x = 1000,
        .left_y = -5000,
        .right_x = 12,
        .right_y = -24};

    const auto snapshot = read_input_snapshot(raw.data(), &current_pad, &previous_pad);
    CHECK(snapshot.current_keys[17U] == layout::key_down_mask);
    CHECK(snapshot.previous_keys[17U] == layout::key_down_mask);
    CHECK(snapshot.current_mouse.delta_x == 32);
    CHECK(snapshot.current_mouse.delta_y == -9);
    CHECK(snapshot.current_mouse.delta_z == 120);
    CHECK(snapshot.current_mouse.buttons[3U] == layout::key_down_mask);
    CHECK(snapshot.previous_mouse.delta_x == -4);
    CHECK(snapshot.previous_mouse.delta_y == 5);
    CHECK(snapshot.previous_mouse.delta_z == -120);
    CHECK(snapshot.current_pad.packet_number == 9U);
    CHECK(snapshot.current_pad.buttons == 0x1000U);
    CHECK(snapshot.current_pad.left_trigger == 64U);
    CHECK(snapshot.current_pad.right_trigger == 3U);
    CHECK(snapshot.current_pad.left_x == 1234);
    CHECK(snapshot.current_pad.left_y == -5678);
    CHECK(snapshot.current_pad.right_x == 42);
    CHECK(snapshot.current_pad.right_y == -84);
    CHECK(snapshot.previous_pad.packet_number == 8U);
    CHECK(snapshot.previous_pad.buttons == 0x2000U);
    CHECK(snapshot.previous_pad.left_x == 1000);
    CHECK(snapshot.previous_pad.right_y == -24);

    SECTION("unreachable pad buffers are neutral") {
        const auto neutral = read_input_snapshot(raw.data(), nullptr, nullptr);
        CHECK(neutral.current_pad.packet_number == 0U);
        CHECK(neutral.current_pad.buttons == 0U);
        CHECK(neutral.current_pad.left_trigger == 0U);
        CHECK(neutral.previous_pad.packet_number == 0U);
        CHECK(neutral.previous_pad.buttons == 0U);
        CHECK(neutral.previous_pad.right_trigger == 0U);
        CHECK(neutral.current_mouse.delta_x == current_mouse.delta_x);
        CHECK(neutral.current_keys[17U] == layout::key_down_mask);
    }
    SECTION("either pad buffer can independently be unavailable") {
        const auto partial = read_input_snapshot(raw.data(), &current_pad, nullptr);
        CHECK(partial.current_pad.buttons == current_pad.buttons);
        CHECK(partial.previous_pad.packet_number == 0U);
        CHECK(partial.previous_pad.buttons == 0U);
    }
}

TEST_CASE("Input activity tracks key and mouse edges, held input and wheel direction",
    "[gamebryo][input]") {
    FrameState frame;
    CHECK_FALSE(classify_input_activity(frame.snapshot()).kbm_held);

    frame.curr_keys[0x11U] = 0x7FU;
    frame.curr_mouse.buttons[2U] = 0x7FU;
    auto activity = classify_input_activity(frame.snapshot());
    CHECK_FALSE(activity.kbm_button_or_key_edge);
    CHECK_FALSE(activity.kbm_held);

    frame.curr_keys[0x11U] = layout::key_down_mask;
    frame.curr_mouse.buttons[2U] = layout::key_down_mask;
    activity = classify_input_activity(frame.snapshot());
    CHECK(activity.kbm_button_or_key_edge);
    CHECK(activity.kbm_held);
    CHECK(activity.mouse_move_manhattan == 0);

    frame.prev_keys = frame.curr_keys;
    frame.prev_mouse = frame.curr_mouse;
    activity = classify_input_activity(frame.snapshot());
    CHECK_FALSE(activity.kbm_button_or_key_edge);
    CHECK(activity.kbm_held);

    frame.curr_mouse.delta_x = 17;
    frame.curr_mouse.delta_y = -19;
    frame.curr_mouse.delta_z = -120;
    activity = classify_input_activity(frame.snapshot());
    CHECK(activity.kbm_wheel);
    CHECK(activity.mouse_move_manhattan == 36);
    frame.curr_mouse.delta_z = 120;
    CHECK(classify_input_activity(frame.snapshot()).kbm_wheel);
}

TEST_CASE("Input activity handles signed minima and classifies gamepad edges",
    "[gamebryo][input]") {
    FrameState frame;
    frame.curr_mouse.delta_x = std::numeric_limits<std::int32_t>::min();
    frame.curr_mouse.delta_y = std::numeric_limits<std::int32_t>::min();
    frame.curr_pad.left_x = std::numeric_limits<std::int16_t>::min();
    frame.curr_pad.right_y = std::numeric_limits<std::int16_t>::min();
    frame.curr_pad.left_trigger = layout::trigger_threshold + 1U;
    auto activity = classify_input_activity(frame.snapshot());
    CHECK(activity.mouse_move_manhattan ==
          2LL * (static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max()) + 1LL));
    CHECK(activity.pad_stick_active);
    CHECK(activity.pad_button_or_trigger_edge);
    CHECK(activity.pad_held);

    frame.prev_pad = frame.curr_pad;
    activity = classify_input_activity(frame.snapshot());
    CHECK_FALSE(activity.pad_button_or_trigger_edge);
    frame.curr_pad.buttons = 0x8000U;
    CHECK(classify_input_activity(frame.snapshot()).pad_button_or_trigger_edge);

    SECTION("trigger activation is strict and considers both triggers") {
        FrameState trigger;
        trigger.curr_pad.left_trigger = layout::trigger_threshold;
        trigger.prev_pad.left_trigger = layout::trigger_threshold;
        trigger.curr_pad.right_trigger = layout::trigger_threshold;
        trigger.prev_pad.right_trigger = layout::trigger_threshold;
        CHECK_FALSE(classify_input_activity(trigger.snapshot()).pad_held);
        trigger.curr_pad.right_trigger = layout::trigger_threshold + 1U;
        CHECK(classify_input_activity(trigger.snapshot()).pad_button_or_trigger_edge);
        CHECK(classify_input_activity(trigger.snapshot()).pad_held);
    }
}

TEST_CASE("Keyboard and mouse activity switches cleanly from gamepad mode", "[gamebryo][input]") {
    SECTION("keyboard key press takes precedence over a deflected stick") {
        FrameState frame;
        frame.curr_keys[0x0FU] = layout::key_down_mask;
        frame.curr_pad.left_y = 20000;
        const auto activity = classify_input_activity(frame.snapshot());
        CHECK(activity.kbm_button_or_key_edge);
        CHECK(activity.pad_stick_active);
        CHECK(choose_disable_gamepad(false, true, activity));
    }
    SECTION("small mouse jitter stays on gamepad until the exact threshold") {
        FrameState frame;
        frame.curr_mouse.delta_x = 2;
        frame.curr_mouse.delta_y = -1;
        CHECK_FALSE(choose_disable_gamepad(false, true, classify_input_activity(frame.snapshot())));
        frame.curr_mouse.delta_x = 3;
        CHECK(choose_disable_gamepad(false, true, classify_input_activity(frame.snapshot())));
        frame.curr_mouse.delta_y = 0;
        CHECK_FALSE(choose_disable_gamepad(false, true, classify_input_activity(frame.snapshot())));
        frame.curr_mouse.delta_x = 4;
        CHECK(choose_disable_gamepad(false, true, classify_input_activity(frame.snapshot())));
    }
    SECTION("active pad uses the higher mouse motion threshold") {
        FrameState frame;
        frame.curr_pad.left_x = 18000;
        frame.curr_mouse.delta_x = layout::mouse_switch_threshold_pad_active - 1;
        CHECK_FALSE(choose_disable_gamepad(false, true, classify_input_activity(frame.snapshot())));
        ++frame.curr_mouse.delta_x;
        CHECK(choose_disable_gamepad(false, true, classify_input_activity(frame.snapshot())));
    }
    SECTION("wheel and mouse-button edges switch regardless of direction or stick") {
        for (const auto wheel : {-120, 120}) {
            FrameState frame;
            frame.curr_pad.right_x = 20000;
            frame.curr_mouse.delta_z = wheel;
            CHECK(choose_disable_gamepad(false, true, classify_input_activity(frame.snapshot())));
        }
        FrameState button;
        button.curr_pad.left_y = 20000;
        button.curr_mouse.buttons[0U] = layout::key_down_mask;
        CHECK(choose_disable_gamepad(false, true, classify_input_activity(button.snapshot())));
    }
    SECTION("an already-held key can switch from an idle pad") {
        FrameState frame;
        frame.curr_keys[0x11U] = layout::key_down_mask;
        frame.prev_keys[0x11U] = layout::key_down_mask;
        CHECK(choose_disable_gamepad(false, true, classify_input_activity(frame.snapshot())));
    }
}

TEST_CASE("Gamepad activity switches back and ignores stick drift", "[gamebryo][input]") {
    SECTION("coordinates at deadzone remain idle") {
        FrameState frame;
        frame.curr_pad.left_x = static_cast<std::int16_t>(layout::left_stick_deadzone);
        frame.curr_pad.right_y = static_cast<std::int16_t>(-layout::right_stick_deadzone);
        CHECK(choose_disable_gamepad(true, true, classify_input_activity(frame.snapshot())));
    }
    SECTION("either stick beyond deadzone switches back") {
        for (const auto sign : {-1, 1}) {
            FrameState frame;
            frame.curr_pad.left_x =
                static_cast<std::int16_t>(sign * (layout::left_stick_deadzone + 1));
            CHECK_FALSE(
                choose_disable_gamepad(true, true, classify_input_activity(frame.snapshot())));
            frame.curr_pad.left_x = 0;
            frame.curr_pad.right_y =
                static_cast<std::int16_t>(sign * (layout::right_stick_deadzone + 1));
            CHECK_FALSE(
                choose_disable_gamepad(true, true, classify_input_activity(frame.snapshot())));
        }
    }
    SECTION("a held movement key defeats stick drift") {
        FrameState frame;
        frame.curr_keys[0x11U] = layout::key_down_mask;
        frame.prev_keys[0x11U] = layout::key_down_mask;
        frame.curr_pad.left_y = 20000;
        CHECK(choose_disable_gamepad(true, true, classify_input_activity(frame.snapshot())));
    }
    SECTION("fresh button and either trigger edges switch back") {
        FrameState button;
        button.curr_keys[0x11U] = layout::key_down_mask;
        button.prev_keys[0x11U] = layout::key_down_mask;
        button.curr_pad.buttons = 0x2000U;
        CHECK_FALSE(choose_disable_gamepad(true, true, classify_input_activity(button.snapshot())));

        for (const bool left : {false, true}) {
            FrameState trigger;
            auto& current = left ? trigger.curr_pad.left_trigger : trigger.curr_pad.right_trigger;
            auto& previous = left ? trigger.prev_pad.left_trigger : trigger.prev_pad.right_trigger;
            current = layout::trigger_threshold + 1U;
            previous = layout::trigger_threshold;
            CHECK_FALSE(
                choose_disable_gamepad(true, true, classify_input_activity(trigger.snapshot())));
        }
    }
    SECTION("simultaneous key and pad edges preserve the current mode") {
        FrameState frame;
        frame.curr_keys[0x11U] = layout::key_down_mask;
        frame.curr_pad.buttons = 0x1000U;
        const auto activity = classify_input_activity(frame.snapshot());
        CHECK_FALSE(choose_disable_gamepad(false, true, activity));
        CHECK(choose_disable_gamepad(true, true, activity));
    }
    SECTION("disconnect preserves the previous mode") {
        FrameState frame;
        frame.curr_keys[0x0FU] = layout::key_down_mask;
        CHECK_FALSE(
            choose_disable_gamepad(false, false, classify_input_activity(frame.snapshot())));
        frame.curr_keys.fill(0U);
        frame.curr_pad.buttons = 0x1000U;
        CHECK(choose_disable_gamepad(true, false, classify_input_activity(frame.snapshot())));
    }
}

TEST_CASE("Gyro look preserves controller mode and yields to the right stick",
    "[gamebryo][input]") {
    FrameState frame;
    unsigned queries{};
    const auto active = [&] {
        ++queries;
        return true;
    };
    CHECK_FALSE(route_input(frame.snapshot(), false, true, active).mouse_look);
    CHECK(queries == 0U);

    frame.curr_mouse.delta_x = 1;
    auto route = route_input(frame.snapshot(), false, true, active);
    CHECK(route.mouse_look);
    CHECK(route.gyro_motion);
    CHECK_FALSE(route.disable_gamepad);
    CHECK(queries == 1U);

    SECTION("both stick axes win at and beyond the native threshold") {
        for (const auto axis : {0, 1}) {
            for (const auto sign : {-1, 1}) {
                frame.curr_pad = {};
                auto& stick = axis == 0 ? frame.curr_pad.right_x : frame.curr_pad.right_y;
                stick = static_cast<std::int16_t>(sign * (layout::look_stick_threshold - 1));
                CHECK(route_input(frame.snapshot(), false, true, [] { return true; }).mouse_look);
                stick = static_cast<std::int16_t>(sign * layout::look_stick_threshold);
                route = route_input(frame.snapshot(), false, true, [] { return true; });
                CHECK_FALSE(route.mouse_look);
                CHECK_FALSE(route.disable_gamepad);
            }
        }
        frame.curr_pad.right_x = std::numeric_limits<std::int16_t>::min();
        CHECK_FALSE(route_input(frame.snapshot(), false, true, [] { return true; }).mouse_look);
    }

    SECTION("an unavailable look hook falls back to normal switching") {
        queries = 0U;
        frame.curr_pad.left_trigger = 200U;
        frame.prev_pad = frame.curr_pad;
        frame.curr_mouse.delta_x = 15;
        CHECK_FALSE(route_input(frame.snapshot(), false, false, active).disable_gamepad);
        frame.curr_mouse.delta_x = 16;
        route = route_input(frame.snapshot(), false, false, active);
        CHECK(route.disable_gamepad);
        CHECK_FALSE(route.mouse_look);
        CHECK(queries == 0U);
    }
}

TEST_CASE("Only live gyro motion gets one buffered poll after release", "[gamebryo][input]") {
    FrameState frame;
    frame.curr_pad.left_trigger = 200U;
    frame.curr_mouse.delta_x = 40;
    const auto aim = route_input(frame.snapshot(), false, true, [] { return true; });
    REQUIRE(aim.mouse_look);
    REQUIRE(aim.gyro_motion);

    frame.prev_pad = frame.curr_pad;
    frame.curr_pad.left_trigger = 0U;
    frame.curr_mouse.delta_x = 9;
    const auto inactive = [] {
        return false;
    };
    SECTION("a final accumulated delta is consumed once") {
        const auto final_sample = route_input(frame.snapshot(), false, true, inactive, aim);
        CHECK(final_sample.mouse_look);
        CHECK_FALSE(final_sample.gyro_motion);
        CHECK_FALSE(final_sample.disable_gamepad);
        frame.prev_pad = frame.curr_pad;
        const auto next_sample = route_input(frame.snapshot(), false, true, inactive, final_sample);
        CHECK_FALSE(next_sample.mouse_look);
        CHECK(next_sample.disable_gamepad);
    }
    SECTION("an idle poll clears the allowance") {
        frame.curr_mouse.delta_x = 0;
        const auto idle = route_input(frame.snapshot(), false, true, inactive, aim);
        CHECK_FALSE(idle.mouse_look);
        CHECK_FALSE(idle.gyro_motion);
        frame.curr_mouse.delta_x = 9;
        CHECK(route_input(frame.snapshot(), false, true, inactive, idle).disable_gamepad);
    }
    SECTION("clicks and unavailable hooks take precedence") {
        CHECK(route_input(frame.snapshot(), false, false, inactive, aim).disable_gamepad);
        frame.curr_mouse.buttons[0U] = layout::key_down_mask;
        CHECK(route_input(frame.snapshot(), false, true, inactive, aim).disable_gamepad);
    }
}

TEST_CASE("Gyro motion returns to the gamepad while keyboard input remains held",
    "[gamebryo][input]") {
    FrameState frame;
    frame.curr_keys[0x11U] = layout::key_down_mask;
    frame.prev_keys[0x11U] = layout::key_down_mask;
    frame.curr_pad.left_trigger = 200U;
    frame.curr_mouse.delta_x = 60;
    const auto active = [] {
        return true;
    };
    const auto route = route_input(frame.snapshot(), true, true, active);
    CHECK_FALSE(route.disable_gamepad);
    CHECK(route.mouse_look);
    CHECK(route.gyro_motion);
}

TEST_CASE("LT alone cannot claim mouse movement and switch preservation follows live gyro",
    "[gamebryo][input]") {
    FrameState frame;
    frame.curr_mouse.delta_x = 100;
    for (const auto value : {0U, 30U, 31U, 127U, 128U, 255U}) {
        CAPTURE(value);
        frame.curr_pad.left_trigger = static_cast<std::uint8_t>(value);
        frame.prev_pad = frame.curr_pad;
        const auto result = route_input(frame.snapshot(), false, true, [] { return false; });
        CHECK(result.disable_gamepad);
        CHECK_FALSE(result.mouse_look);
    }

    frame = {};
    frame.curr_pad.left_trigger = 200U;
    frame.curr_pad.left_x = 18000;
    frame.curr_mouse.delta_x = 80;
    frame.curr_mouse.delta_y = -40;
    bool gyro = true;
    const auto route = [&](bool disabled) {
        return route_input(frame.snapshot(), disabled, true, [&] { return gyro; });
    };
    CHECK_FALSE(route(true).disable_gamepad);
    frame.prev_pad = frame.curr_pad;
    CHECK_FALSE(route(false).disable_gamepad);

    SECTION("mouse movement can switch devices when there is no prior gyro sample") {
        frame.curr_pad.left_trigger = layout::trigger_threshold;
        gyro = false;
    }
    SECTION("right trigger alone does not activate gyro") {
        frame.prev_pad.right_trigger = 200U;
        frame.curr_pad.right_trigger = 200U;
        frame.curr_pad.left_trigger = 0U;
        gyro = false;
    }
    SECTION("a wheel event during aim takes precedence") {
        frame.curr_mouse.delta_z = 120;
    }
    SECTION("a mouse click during aim takes precedence") {
        frame.curr_mouse.buttons[0U] = layout::key_down_mask;
    }
    SECTION("a fresh keyboard press during aim takes precedence") {
        frame.curr_keys[0x0FU] = layout::key_down_mask;
    }
    const auto result = route(false);
    CHECK(result.disable_gamepad);
    CHECK_FALSE(result.mouse_look);
}

TEST_CASE("Gamebryo applies one device decision to the poll and the camera", "[gamebryo][input]") {
    std::array<std::uint8_t, layout::previous_mouse_offset + sizeof(MouseStateView)> bytes{};
    const void* globals = bytes.data();
    std::uint8_t connected = 1;
    std::uint8_t disabled = 0;
    std::uint8_t using_pad = 1;
    XInputStateView pad{.left_trigger = 230, .left_x = 19000};
    XInputStateView previous = pad;
    const fallout_gamebryo::InputAddresses addresses{
        .globals = std::bit_cast<std::uintptr_t>(&globals),
        .connected = std::bit_cast<std::uintptr_t>(&connected),
        .disabled = std::bit_cast<std::uintptr_t>(&disabled),
        .using_gamepad = std::bit_cast<std::uintptr_t>(&using_pad),
        .current_pad = std::bit_cast<std::uintptr_t>(&pad),
        .previous_pad = std::bit_cast<std::uintptr_t>(&previous),
    };
    bool active = true;
    bool can_switch = true;
    unsigned switches{};
    unsigned queries{};
    fallout_gamebryo::InputRoute route{};
    const auto poll = [&](std::int32_t delta_x) {
        const MouseStateView mouse{.delta_x = delta_x};
        std::memcpy(bytes.data() + layout::current_mouse_offset, &mouse, sizeof(mouse));
        route = fallout_gamebryo::sync_input(
            bytes.data(),
            addresses,
            true,
            route,
            [&] {
                ++queries;
                return active;
            },
            [&](bool value) {
                ++switches;
                if (can_switch) {
                    bytes[layout::disable_gamepad_offset] = disabled = value ? 1U : 0U;
                }
                return can_switch;
            });
    };
    poll(100);
    REQUIRE(route.mouse_look);
    REQUIRE(queries == 1U);
    REQUIRE(switches == 0U);
    SECTION("rapid trigger release while walking retains the stick and drains one delta") {
        active = false;
        pad.left_trigger = 0;
        poll(40);
        CHECK(route.mouse_look);
        CHECK_FALSE(route.gyro_motion);
        poll(0);
        CHECK_FALSE(route.mouse_look);
        CHECK(switches == 0U);
        CHECK(using_pad == 1U);
        poll(40);
        CHECK(switches == 1U);
        CHECK(using_pad == 0U);
        CHECK(disabled == 1U);
        poll(0);
        CHECK(switches == 2U);
        CHECK(using_pad == 1U);
        CHECK(disabled == 0U);
    }
    SECTION("disconnection and a different input object clear buffered motion") {
        connected = 0;
        poll(50);
        CHECK_FALSE(route.gyro_motion);
        CHECK_FALSE(route.mouse_look);
        connected = 1;
        globals = nullptr;
        poll(50);
        CHECK_FALSE(route.mouse_look);
        CHECK(queries == 1U);
        CHECK(switches == 0U);
    }
    SECTION("a failed poll ignores stale buttons and the previous gyro allowance") {
        using_pad = 0;
        pad.buttons = 0x1000U;
        poll(4);
        CHECK_FALSE(route.mouse_look);
        CHECK(queries == 1U);
        CHECK(switches == 1U);
        CHECK(disabled == 1U);
    }
    SECTION("a refused mode change never fabricates a successful transition") {
        bytes[layout::current_keys_offset] = layout::key_down_mask;
        can_switch = false;
        poll(40);
        CHECK(switches == 1U);
        CHECK_FALSE(route.disable_gamepad);
        CHECK_FALSE(route.mouse_look);
        CHECK_FALSE(route.gyro_motion);
        CHECK(using_pad == 1U);
    }
}

} // namespace
