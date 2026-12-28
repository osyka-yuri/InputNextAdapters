#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <fallout_gamebryo/settings.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>

namespace {
using fallout_gamebryo::ConfigError;
using fallout_gamebryo::ConfigStatus;
using fallout_gamebryo::Settings;

[[nodiscard]] bool declares_section(const std::string& text, std::string_view name) {
    const auto header = "[" + std::string{name} + "]";
    std::string_view remaining = text;
    while (!remaining.empty()) {
        const auto newline = remaining.find('\n');
        auto line = newline == std::string_view::npos ? remaining : remaining.substr(0U, newline);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1U);
        }
        if (line == header) {
            return true;
        }
        if (newline == std::string_view::npos) {
            break;
        }
        remaining.remove_prefix(newline + 1U);
    }
    return false;
}

TEST_CASE("The " INPUTNEXT_FALLOUT_INI_NAME
          " reference INI lists every profile at its default settings",
    "[fallout-gamebryo][configuration]") {
    const std::filesystem::path directory{INPUTNEXT_FALLOUT_INI_DIRECTORY};
    const auto reference_path = directory / INPUTNEXT_FALLOUT_INI_NAME ".reference.ini";
    const auto reference = std::make_unique<Settings>();
    REQUIRE(fallout_gamebryo::read_config(reference_path, *reference) == ConfigStatus::loaded);
    std::ifstream file{reference_path};
    REQUIRE(file.is_open());
    const std::string text{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};

    const auto defaults = std::make_unique<Settings>();
    for (const auto* const section : {"General", "Controls", "Effects", "Logging", "LED"}) {
        CAPTURE(section);
        CHECK(declares_section(text, section));
    }
    CHECK(text.contains("AllowKeyboardMouseWithGamepad=true"));
    CHECK(reference->enabled == defaults->enabled);
    CHECK(reference->controller_slot == defaults->controller_slot);
    CHECK(reference->attack_trigger == defaults->attack_trigger);
    CHECK(reference->aim_trigger == defaults->aim_trigger);
    CHECK(reference->body_enabled == defaults->body_enabled);
    CHECK(reference->triggers_enabled == defaults->triggers_enabled);
    CHECK(reference->audio_haptics_enabled == defaults->audio_haptics_enabled);
    CHECK(reference->gait_cues == defaults->gait_cues);
    CHECK(reference->body_scale == defaults->body_scale);
    CHECK(reference->trigger_scale == defaults->trigger_scale);
    CHECK(reference->diagnostics == defaults->diagnostics);
    CHECK(reference->led.enabled == defaults->led.enabled);
    CHECK(reference->led.health_enabled == defaults->led.health_enabled);
    CHECK(reference->led.stealth_enabled == defaults->led.stealth_enabled);
    CHECK(reference->led.radiation_enabled == defaults->led.radiation_enabled);
    CHECK(reference->led.critical_enter == defaults->led.critical_enter);
    CHECK(reference->led.critical_exit == defaults->led.critical_exit);
    for (const auto& profile : fallout_gamebryo::body_profiles) {
        CAPTURE(profile.section);
        const auto index = static_cast<std::size_t>(profile.effect);
        CHECK(declares_section(text, profile.section));
        CHECK(reference->body[index].enabled == defaults->body[index].enabled);
        CHECK(reference->body[index].strength_scale == defaults->body[index].strength_scale);
        CHECK(reference->body[index].duration_scale == defaults->body[index].duration_scale);
    }
    for (const auto& profile : fallout_gamebryo::trigger_profiles) {
        CAPTURE(profile.section);
        const auto index = static_cast<std::size_t>(profile.profile);
        CHECK(declares_section(text, profile.section));
        CHECK(reference->trigger[index].enabled == defaults->trigger[index].enabled);
        CHECK(reference->trigger[index].strength_scale == defaults->trigger[index].strength_scale);
        CHECK(reference->trigger[index].resistance_start ==
              defaults->trigger[index].resistance_start);
    }

    const auto active = std::make_unique<Settings>();
    active->allow_keyboard_mouse_with_gamepad = false;
    REQUIRE(fallout_gamebryo::read_config(directory / INPUTNEXT_FALLOUT_INI_NAME ".ini", *active) ==
            ConfigStatus::loaded);
    CHECK(active->enabled == reference->enabled);
    CHECK(active->controller_slot == reference->controller_slot);
    CHECK(active->body_enabled == reference->body_enabled);
    CHECK(active->triggers_enabled == reference->triggers_enabled);
    CHECK(active->audio_haptics_enabled == reference->audio_haptics_enabled);
    CHECK(active->gait_cues == reference->gait_cues);
    CHECK(active->diagnostics == reference->diagnostics);
    CHECK(active->led.enabled == reference->led.enabled);
    CHECK(active->led.health_enabled == reference->led.health_enabled);
    CHECK(active->led.stealth_enabled == reference->led.stealth_enabled);
    CHECK(active->led.radiation_enabled == reference->led.radiation_enabled);
    CHECK(
        active->allow_keyboard_mouse_with_gamepad == reference->allow_keyboard_mouse_with_gamepad);
    CHECK(active->allow_keyboard_mouse_with_gamepad);
    REQUIRE(fallout_gamebryo::parse_config("[LED]\nStealthEnabled=false\n", *active) ==
            ConfigStatus::loaded);
    CHECK_FALSE(active->led.stealth_enabled);
}

TEST_CASE("Missing and unreadable " INPUTNEXT_FALLOUT_INI_NAME " settings are distinct",
    "[fallout-gamebryo][configuration]") {
    const auto settings = std::make_unique<Settings>();
    ConfigError error{};
    const std::filesystem::path directory{INPUTNEXT_FALLOUT_INI_DIRECTORY};
    CHECK(fallout_gamebryo::read_config(directory / "DoesNotExist.ini", *settings, &error) ==
          ConfigStatus::missing);
    CHECK(fallout_gamebryo::read_config(directory, *settings, &error) == ConfigStatus::io_error);
}
} // namespace
