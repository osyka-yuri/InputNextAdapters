#include "common/native/byte_patch.hpp"
#include "keyboard_bypass_test_support.hpp"
#include "native/keyboard_bypass_plan.hpp"

#include <catch2/catch_test_macros.hpp>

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
    std::vector<std::byte> image(synthetic_image_size, std::byte{0xCCU});
    write_signature_windows(image, original_ja_opcode);
    const auto sections = executable_sections();

    const auto plan = plan_control_map_keyboard_bypass(image, sections);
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
    const auto applied = apply_control_map_keyboard_bypass(plan, target, backend);
    REQUIRE(applied.status == PatchTransactionStatus::applied);
    CHECK(applied.byte_state == PatchByteState::patched);
    CHECK(applied.all_caches_flushed);
    CHECK(applied.all_protections_restored);
    CHECK(backend.write_calls == 2U);
    CHECK(image[0x166F670U] == std::byte{patched_jne_opcode});
    CHECK(image[0x1670B33U] == std::byte{patched_jne_opcode});
    CHECK(image[0x166F670U - 1U] == std::byte{0x01U});
    CHECK(image[0x166F670U + 1U] == std::byte{0x08U});

    const auto stale_apply = apply_control_map_keyboard_bypass(plan, target, backend);
    CHECK(stale_apply.status == PatchTransactionStatus::already_patched);
    CHECK(stale_apply.byte_state == PatchByteState::patched);
    CHECK(backend.write_calls == 2U);

    const auto rescan = plan_control_map_keyboard_bypass(image, sections);
    REQUIRE(rescan.status == ControlMapPlanStatus::already_patched);
    const auto rescan_apply = apply_control_map_keyboard_bypass(rescan, target, backend);
    CHECK(rescan_apply.status == PatchTransactionStatus::already_patched);
    CHECK(rescan_apply.byte_state == PatchByteState::patched);
    CHECK(backend.write_calls == 2U);
}

TEST_CASE("fallout4.keyboard_bypass.rejects_invalid_gate_plans",
    "[unit][fallout4][keyboard_bypass]") {
    std::vector<std::byte> image(synthetic_image_size, std::byte{0xCCU});
    write_signature_windows(image, original_ja_opcode);
    const auto sections = executable_sections();

    SECTION("rejects writable code sections") {
        const auto writable_sections =
            executable_sections(image_section_execute | image_section_read | image_section_write);
        CHECK(plan_control_map_keyboard_bypass(image, writable_sections).status ==
              ControlMapPlanStatus::signature_mismatch);
    }

    SECTION("rejects corrupted gate signature byte") {
        image[0x166F663U + 3U] = std::byte{0x42U};
        CHECK(plan_control_map_keyboard_bypass(image, sections).status ==
              ControlMapPlanStatus::signature_mismatch);
    }

    SECTION("rejects mixed original and already-patched gates") {
        image[0x1670B33U] = std::byte{patched_jne_opcode};
        CHECK(plan_control_map_keyboard_bypass(image, sections).status ==
              ControlMapPlanStatus::unexpected_site_state);
    }
}
