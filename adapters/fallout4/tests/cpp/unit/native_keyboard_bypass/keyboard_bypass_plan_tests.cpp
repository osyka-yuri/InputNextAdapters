#include "common/native/byte_patch.hpp"
#include "keyboard_bypass_test_support.hpp"
#include "native/keyboard_bypass_plan.hpp"
#include "native/runtime_profile.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

using namespace fallout4_adapter::native;
using namespace fallout4_adapter::native::tests;
using namespace inputnext::adapters::native;

} // namespace

TEST_CASE("fallout4.keyboard_bypass.plans_and_applies_verified_gates",
    "[unit][fallout4][keyboard_bypass]") {
    const auto verify_apply = [](std::uint32_t characteristics) {
        std::vector<std::byte> image(synthetic_image_size, std::byte{0xCCU});
        write_signature_windows(image, original_ja_opcode);
        const auto sections = executable_sections(characteristics);

        const auto plan =
            plan_control_map_keyboard_bypass(image, sections, GameRuntime::ae_1_11_240);
        REQUIRE(plan.status == ControlMapPlanStatus::ready_to_patch);
        CHECK(plan.patch_rvas[0] == 0x166F670U);
        CHECK(plan.patch_rvas[1] == 0x1670B33U);

        const auto image_base = reinterpret_cast<std::uintptr_t>(image.data());
        const ControlMapPatchTarget target{
            .image_base = image_base,
            .image_size = image.size(),
            .sections = sections,
        };

        TestScriptedBackend backend{.memory = &image, .base_address = image_base};
        const auto applied =
            apply_control_map_keyboard_bypass(plan, target, backend, GameRuntime::ae_1_11_240);
        REQUIRE(applied.status == PatchTransactionStatus::applied);
        CHECK(applied.byte_state == PatchByteState::patched);
        CHECK(applied.all_caches_flushed);
        CHECK(applied.all_protections_restored);
        CHECK(backend.write_calls == 2U);
        CHECK(image[0x166F670U] == std::byte{patched_jne_opcode});
        CHECK(image[0x1670B33U] == std::byte{patched_jne_opcode});
        CHECK(image[0x166F670U - 1U] == std::byte{0x01U});
        CHECK(image[0x166F670U + 1U] == std::byte{0x08U});

        const auto stale_apply =
            apply_control_map_keyboard_bypass(plan, target, backend, GameRuntime::ae_1_11_240);
        CHECK(stale_apply.status == PatchTransactionStatus::already_patched);
        CHECK(stale_apply.byte_state == PatchByteState::patched);
        CHECK(backend.write_calls == 2U);

        const auto rescan =
            plan_control_map_keyboard_bypass(image, sections, GameRuntime::ae_1_11_240);
        REQUIRE(rescan.status == ControlMapPlanStatus::already_patched);
        const auto rescan_apply =
            apply_control_map_keyboard_bypass(rescan, target, backend, GameRuntime::ae_1_11_240);
        CHECK(rescan_apply.status == PatchTransactionStatus::already_patched);
        CHECK(rescan_apply.byte_state == PatchByteState::patched);
        CHECK(backend.write_calls == 2U);
    };

    SECTION("applies cleanly to readable executable sections") {
        verify_apply(image_section_execute | image_section_read);
    }

    SECTION("applies cleanly to writable executable sections") {
        verify_apply(image_section_execute | image_section_read | image_section_write);
    }
}

TEST_CASE("fallout4.keyboard_bypass.rejects_invalid_gate_plans",
    "[unit][fallout4][keyboard_bypass]") {
    std::vector<std::byte> image(synthetic_image_size, std::byte{0xCCU});
    write_signature_windows(image, original_ja_opcode);
    const auto sections = executable_sections();

    SECTION("rejects non-executable code sections") {
        const auto non_exec_sections = executable_sections(image_section_read);
        CHECK(plan_control_map_keyboard_bypass(image, non_exec_sections, GameRuntime::ae_1_11_240)
                  .status == ControlMapPlanStatus::signature_mismatch);
    }

    SECTION("rejects corrupted gate signature byte") {
        image[0x166F663U + 3U] = std::byte{0x42U};
        CHECK(plan_control_map_keyboard_bypass(image, sections, GameRuntime::ae_1_11_240).status ==
              ControlMapPlanStatus::signature_mismatch);
    }

    SECTION("rejects mixed original and already-patched gates") {
        image[0x1670B33U] = std::byte{patched_jne_opcode};
        CHECK(plan_control_map_keyboard_bypass(image, sections, GameRuntime::ae_1_11_240).status ==
              ControlMapPlanStatus::unexpected_site_state);
    }
}

TEST_CASE("fallout4.keyboard_bypass.plans_and_applies_og_single_gate",
    "[unit][fallout4][keyboard_bypass]") {
    constexpr std::uint32_t og_image_size = 0x1B30000U;
    std::vector<std::byte> image(og_image_size, std::byte{0xCCU});
    const auto& og_gate = control_map_gate_signatures(GameRuntime::og_1_10_163)[0];
    std::ranges::transform(og_gate.expected_window,
        image.begin() + static_cast<std::ptrdiff_t>(og_gate.window_rva),
        [](std::uint8_t value) noexcept { return std::byte{value}; });
    const std::array sections{
        ImageSectionRange{
            .rva = text_section_rva,
            .size = og_image_size - text_section_rva,
            .characteristics = image_section_execute | image_section_read,
        },
    };

    const auto plan = plan_control_map_keyboard_bypass(image, sections, GameRuntime::og_1_10_163);
    REQUIRE(plan.status == ControlMapPlanStatus::ready_to_patch);
    REQUIRE(plan.gate_count == 1U);
    CHECK(plan.patch_rvas[0] == 0x1B29B2CU);

    const auto image_base = reinterpret_cast<std::uintptr_t>(image.data());
    const ControlMapPatchTarget target{
        .image_base = image_base,
        .image_size = image.size(),
        .sections = sections,
    };

    TestScriptedBackend backend{.memory = &image, .base_address = image_base};
    const auto applied =
        apply_control_map_keyboard_bypass(plan, target, backend, GameRuntime::og_1_10_163);
    REQUIRE(applied.status == PatchTransactionStatus::applied);
    CHECK(applied.byte_state == PatchByteState::patched);
    CHECK(backend.write_calls == 1U);
    CHECK(image[0x1B29B2CU] == std::byte{patched_jne_opcode});
    CHECK(image[0x1B29B2CU - 1U] == std::byte{0x01U});
    CHECK(image[0x1B29B2CU + 1U] == std::byte{0x16U});

    const auto rescan = plan_control_map_keyboard_bypass(image, sections, GameRuntime::og_1_10_163);
    REQUIRE(rescan.status == ControlMapPlanStatus::already_patched);
    const auto verified =
        apply_control_map_keyboard_bypass(rescan, target, backend, GameRuntime::og_1_10_163);
    CHECK(verified.status == PatchTransactionStatus::already_patched);
    CHECK(backend.write_calls == 1U);

    // Mismatched runtime gate count or corrupted surrounding byte rejects cleanly.
    CHECK(
        apply_control_map_keyboard_bypass(plan, target, backend, GameRuntime::ae_1_11_240).status ==
        PatchTransactionStatus::rejected_plan);
    image[0x1B29B20U + 2U] = std::byte{0x42U};
    CHECK(plan_control_map_keyboard_bypass(image, sections, GameRuntime::og_1_10_163).status ==
          ControlMapPlanStatus::signature_mismatch);
}
