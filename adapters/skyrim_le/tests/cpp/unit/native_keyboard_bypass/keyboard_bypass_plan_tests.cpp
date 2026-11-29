#include "keyboard_bypass_test_support.hpp"
#include "native/keyboard_bypass_plan.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace {

using namespace skyrim_adapter::native;
using namespace skyrim_adapter::native::tests;

} // namespace

TEST_CASE("skyrim_le.keyboard_bypass.supported_runtime_version",
    "[unit][skyrim_le][keyboard_bypass]") {
    CHECK(is_supported_runtime_version(0x09200000U));

    CHECK_FALSE(is_supported_runtime_version(0x08970000U)); // 1.8.151.0
    CHECK_FALSE(is_supported_runtime_version(0x091D0000U)); // 1.9.29.0
    CHECK_FALSE(is_supported_runtime_version(0x09200001U));
    CHECK_FALSE(is_supported_runtime_version(0x01090200U));
    CHECK_FALSE(is_supported_runtime_version(0U));
}

TEST_CASE("skyrim_le.keyboard_bypass.plans_verified_gate", "[unit][skyrim_le][keyboard_bypass]") {
    std::vector<std::byte> image(synthetic_image_size, std::byte{0xCCU});
    const auto sections = executable_sections();

    SECTION("plans verified TESV 1.9.32.0 active gate at RVA 0x00667192") {
        write_gate_window(image, original_jne_opcode);
        const auto plan = plan_control_map_keyboard_bypass(image, sections);
        CHECK(plan.status == ControlMapPlanStatus::ready_to_patch);
        CHECK(plan.patch_rva == 0x00667192U);
    }

    SECTION("recognizes already patched gate across the full 85-byte window") {
        write_gate_window(image, patched_jmp_opcode);
        const auto plan = plan_control_map_keyboard_bypass(image, sections);
        CHECK(plan.status == ControlMapPlanStatus::already_patched);
        CHECK(plan.patch_rva == 0x00667192U);
    }
}

TEST_CASE("skyrim_le.keyboard_bypass.rejects_corrupted_gate_signatures",
    "[unit][skyrim_le][keyboard_bypass]") {
    std::vector<std::byte> image(synthetic_image_size, std::byte{0xCCU});
    const auto sections = executable_sections();
    const auto window_rva = static_cast<std::size_t>(control_map_gate_signature.window_rva);

    SECTION("rejects corrupted ignoreActivateDisabledEvents guard") {
        write_gate_window(image, original_jne_opcode);
        image[window_rva + 6U] = std::byte{0x9BU};
        CHECK(plan_control_map_keyboard_bypass(image, sections).status ==
              ControlMapPlanStatus::signature_mismatch);
    }

    SECTION("rejects corrupted ignoreKeyboardMouse offset") {
        write_gate_window(image, original_jne_opcode);
        image[window_rva + 0x16U] = std::byte{0x98U};
        CHECK(plan_control_map_keyboard_bypass(image, sections).status ==
              ControlMapPlanStatus::signature_mismatch);
    }

    SECTION("rejects altered mouse preservation check") {
        write_gate_window(image, original_jne_opcode);
        image[window_rva + 0x1FU] = std::byte{0x02U};
        CHECK(plan_control_map_keyboard_bypass(image, sections).status ==
              ControlMapPlanStatus::signature_mismatch);
    }

    SECTION("rejects altered patch-adjacent opcode or unexpected gate byte") {
        write_gate_window(image, original_jne_opcode);
        image[window_rva + control_map_gate_signature.patch_offset] = std::byte{0x74U};
        CHECK(plan_control_map_keyboard_bypass(image, sections).status ==
              ControlMapPlanStatus::signature_mismatch);

        write_gate_window(image, original_jne_opcode);
        image[window_rva + control_map_gate_signature.patch_offset + 1U] = std::byte{0x12U};
        CHECK(plan_control_map_keyboard_bypass(image, sections).status ==
              ControlMapPlanStatus::signature_mismatch);
    }

    SECTION("rejects corrupted trailing allowTextInput check") {
        write_gate_window(image, original_jne_opcode);
        image[window_rva + 0x39U] = std::byte{0x99U};
        CHECK(plan_control_map_keyboard_bypass(image, sections).status ==
              ControlMapPlanStatus::signature_mismatch);
    }

    SECTION("rejects corrupted trailing enabledControls check") {
        write_gate_window(image, original_jne_opcode);
        image[window_rva + 0x4BU] = std::byte{0x94U};
        CHECK(plan_control_map_keyboard_bypass(image, sections).status ==
              ControlMapPlanStatus::signature_mismatch);

        write_gate_window(image, original_jne_opcode);
        image[window_rva + 84U] = std::byte{0xDCU};
        CHECK(plan_control_map_keyboard_bypass(image, sections).status ==
              ControlMapPlanStatus::signature_mismatch);
    }
}

TEST_CASE("skyrim_le.keyboard_bypass.rejects_invalid_image_and_section_bounds",
    "[unit][skyrim_le][keyboard_bypass]") {
    std::vector<std::byte> image(synthetic_image_size, std::byte{0xCCU});
    write_gate_window(image, original_jne_opcode);
    const auto sections = executable_sections();

    SECTION("rejects empty image, empty sections, and truncated image bounds") {
        CHECK(plan_control_map_keyboard_bypass({}, sections).status ==
              ControlMapPlanStatus::invalid_image);
        CHECK(plan_control_map_keyboard_bypass(image, {}).status ==
              ControlMapPlanStatus::invalid_image);

        const auto window_end = control_map_gate_signature.window_rva +
                                control_map_gate_signature.expected_window.size();
        const std::array fit_sections{
            ImageSectionRange{
                .rva = text_section_rva,
                .size = static_cast<std::uint32_t>(window_end - text_section_rva),
                .characteristics = image_section_execute | image_section_read,
            },
        };
        const std::span<const std::byte> truncated{image.data(), window_end - 1U};
        CHECK(plan_control_map_keyboard_bypass(truncated, fit_sections).status ==
              ControlMapPlanStatus::signature_mismatch);

        const std::span<const std::byte> exact_fit{image.data(), window_end};
        CHECK(plan_control_map_keyboard_bypass(exact_fit, fit_sections).status ==
              ControlMapPlanStatus::ready_to_patch);
    }

    SECTION("rejects non-executable, writable, execute-only, and discardable sections") {
        CHECK(plan_control_map_keyboard_bypass(image,
                  executable_sections(
                      image_section_execute | image_section_read | image_section_write))
                  .status == ControlMapPlanStatus::signature_mismatch);
        CHECK(plan_control_map_keyboard_bypass(image, executable_sections(image_section_read))
                  .status == ControlMapPlanStatus::signature_mismatch);
        CHECK(plan_control_map_keyboard_bypass(image, executable_sections(image_section_execute))
                  .status == ControlMapPlanStatus::signature_mismatch);
        CHECK(plan_control_map_keyboard_bypass(image,
                  executable_sections(
                      image_section_execute | image_section_read | image_section_discardable))
                  .status == ControlMapPlanStatus::signature_mismatch);
    }

    SECTION("enforces exact section boundary across the 85-byte window") {
        const auto exact_size =
            static_cast<std::uint32_t>(control_map_gate_signature.window_rva - text_section_rva +
                                       control_map_gate_signature.expected_window.size());
        const std::array short_sections{
            ImageSectionRange{
                .rva = text_section_rva,
                .size = exact_size - 1U,
                .characteristics = image_section_execute | image_section_read,
            },
        };
        CHECK(plan_control_map_keyboard_bypass(image, short_sections).status ==
              ControlMapPlanStatus::signature_mismatch);

        const std::array exact_sections{
            ImageSectionRange{
                .rva = text_section_rva,
                .size = exact_size,
                .characteristics = image_section_execute | image_section_read,
            },
        };
        CHECK(plan_control_map_keyboard_bypass(image, exact_sections).status ==
              ControlMapPlanStatus::ready_to_patch);
    }
}
