#include "common/native/byte_patch.hpp"
#include "keyboard_bypass_test_support.hpp"
#include "native/keyboard_bypass_plan.hpp"
#include "native/runtime_profile.hpp"

#include <catch2/catch_test_macros.hpp>

// Include after Catch2 headers because this pulls <Windows.h>.
#include "common/native/windows_byte_patch.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace {

using namespace fallout4_adapter::native;
using namespace fallout4_adapter::native::tests;
using namespace inputnext::adapters::native;

static_assert(BytePatchBackend<ProtectedCodeByteBackend<2>>);

struct Fallout4BypassFixture final {
    std::vector<std::byte> image{synthetic_image_size, std::byte{0xCCU}};
    std::array<ImageSectionRange, 1> sections{executable_sections()};
    ControlMapBypassPlan plan{};

    [[nodiscard]] std::uintptr_t image_base() const noexcept {
        return reinterpret_cast<std::uintptr_t>(image.data());
    }

    [[nodiscard]] ControlMapPatchTarget target() const noexcept {
        return ControlMapPatchTarget{
            .image_base = image_base(),
            .image_size = image.size(),
            .sections = sections,
        };
    }
};

Fallout4BypassFixture make_bypass_fixture() {
    Fallout4BypassFixture fixture{};
    write_signature_windows(fixture.image, original_ja_opcode);
    fixture.plan =
        plan_control_map_keyboard_bypass(fixture.image, fixture.sections, GameRuntime::ae_1_11_240);
    REQUIRE(fixture.plan.status == ControlMapPlanStatus::ready_to_patch);
    return fixture;
}

} // namespace

TEST_CASE("fallout4.keyboard_bypass.handles_write_failures", "[unit][fallout4][keyboard_bypass]") {
    auto fixture = make_bypass_fixture();
    const auto target = fixture.target();
    TestScriptedBackend backend{.memory = &fixture.image, .base_address = target.image_base};

    SECTION("clean failure on site 0 leaves 0 changes") {
        backend.scripted_results[0] = BytePatchResult{
            .written = false,
            .cache_flushed = false,
            .protection_restored = true,
            .win32_error = 5U,
        };
        const auto report = apply_control_map_keyboard_bypass(fixture.plan,
            target,
            backend,
            GameRuntime::ae_1_11_240);
        CHECK(report.status == PatchTransactionStatus::write_failed_clean);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(report.apply_win32_error == 5U);
        CHECK(backend.write_calls == 1U);
        CHECK(fixture.image[0x166F670U] == std::byte{original_ja_opcode});
    }

    SECTION("post-write failure on site 1 rolls back both site 1 and site 0") {
        backend.scripted_results[0] = BytePatchResult{
            .written = true,
            .cache_flushed = true,
            .protection_restored = true,
        };
        backend.scripted_results[1] = BytePatchResult{
            .written = true,
            .cache_flushed = false,
            .protection_restored = true,
        };
        const auto report = apply_control_map_keyboard_bypass(fixture.plan,
            target,
            backend,
            GameRuntime::ae_1_11_240);
        CHECK(report.status == PatchTransactionStatus::write_failed_rolled_back);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(report.all_caches_flushed);
        CHECK(report.all_protections_restored);
        REQUIRE(backend.write_calls == 4U);
        CHECK(backend.write_log[0].site_index == 0U);
        CHECK(backend.write_log[1].site_index == 1U);
        CHECK(backend.write_log[2].site_index == 1U);
        CHECK(backend.write_log[2].value == std::byte{original_ja_opcode});
        CHECK(backend.write_log[3].site_index == 0U);
        CHECK(backend.write_log[3].value == std::byte{original_ja_opcode});
        CHECK(fixture.image[0x166F670U] == std::byte{original_ja_opcode});
        CHECK(fixture.image[0x1670B33U] == std::byte{original_ja_opcode});
    }
}

TEST_CASE("fallout4.keyboard_bypass.reports_incomplete_rollback",
    "[unit][fallout4][keyboard_bypass]") {
    auto fixture = make_bypass_fixture();
    const auto target = fixture.target();
    TestScriptedBackend backend{.memory = &fixture.image, .base_address = target.image_base};

    SECTION("cache flush failure during rollback reports degraded cache state") {
        backend.scripted_results[0] = BytePatchResult{
            .written = true,
            .cache_flushed = true,
            .protection_restored = true,
        };
        backend.scripted_results[1] = BytePatchResult{
            .written = true,
            .cache_flushed = false,
            .protection_restored = true,
        };
        backend.scripted_results[2] = BytePatchResult{
            .written = true,
            .cache_flushed = true,
            .protection_restored = true,
        };
        backend.scripted_results[3] = BytePatchResult{
            .written = true,
            .cache_flushed = false,
            .protection_restored = true,
            .win32_error = 1450U,
        };
        const auto report = apply_control_map_keyboard_bypass(fixture.plan,
            target,
            backend,
            GameRuntime::ae_1_11_240);
        CHECK(report.status == PatchTransactionStatus::write_failed_partial);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK_FALSE(report.all_caches_flushed);
        CHECK(report.all_protections_restored);
        CHECK(report.rollback_win32_error == 1450U);
    }

    SECTION("rollback byte write failure reports mixed byte state") {
        backend.scripted_results[0] = BytePatchResult{
            .written = true,
            .cache_flushed = true,
            .protection_restored = true,
        };
        backend.scripted_results[1] = BytePatchResult{
            .written = false,
            .cache_flushed = false,
            .protection_restored = true,
        };
        backend.scripted_results[2] = BytePatchResult{
            .written = false,
            .cache_flushed = false,
            .protection_restored = true,
        };
        const auto report = apply_control_map_keyboard_bypass(fixture.plan,
            target,
            backend,
            GameRuntime::ae_1_11_240);
        CHECK(report.status == PatchTransactionStatus::write_failed_partial);
        CHECK(report.byte_state == PatchByteState::mixed);
        CHECK(fixture.image[0x166F670U] == std::byte{patched_jne_opcode});
        CHECK(fixture.image[0x1670B33U] == std::byte{original_ja_opcode});
    }
}

TEST_CASE("fallout4.keyboard_bypass.revalidates_live_code", "[unit][fallout4][keyboard_bypass]") {
    auto fixture = make_bypass_fixture();
    const auto target = fixture.target();
    TestScriptedBackend backend{.memory = &fixture.image, .base_address = target.image_base};

    SECTION("adjacent signature modification aborts before writes") {
        fixture.image[0x1670B33U + 1U] = std::byte{0x18U};
        const auto report = apply_control_map_keyboard_bypass(fixture.plan,
            target,
            backend,
            GameRuntime::ae_1_11_240);
        CHECK(report.status == PatchTransactionStatus::verification_failed);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(backend.write_calls == 0U);
    }

    SECTION("external patch opcode modification aborts before writes") {
        fixture.image[0x1670B33U] = std::byte{0xEBU};
        const auto report = apply_control_map_keyboard_bypass(fixture.plan,
            target,
            backend,
            GameRuntime::ae_1_11_240);
        CHECK(report.status == PatchTransactionStatus::verification_failed);
        CHECK(report.byte_state == PatchByteState::unknown);
        CHECK(backend.write_calls == 0U);
    }
}

TEST_CASE("fallout4.keyboard_bypass.revalidates_already_patched_plan",
    "[unit][fallout4][keyboard_bypass]") {
    auto fixture = make_bypass_fixture();
    const auto target = fixture.target();
    auto patched_image = fixture.image;
    write_signature_windows(patched_image, patched_jne_opcode);

    const auto patched_plan =
        plan_control_map_keyboard_bypass(patched_image, fixture.sections, GameRuntime::ae_1_11_240);
    REQUIRE(patched_plan.status == ControlMapPlanStatus::already_patched);

    // Live memory still holds original 0x77 while patched_plan expects 0x75.
    TestScriptedBackend backend{.memory = &fixture.image, .base_address = target.image_base};
    const auto report =
        apply_control_map_keyboard_bypass(patched_plan, target, backend, GameRuntime::ae_1_11_240);
    CHECK(report.status == PatchTransactionStatus::verification_failed);
    CHECK(report.byte_state == PatchByteState::original);
    CHECK(backend.write_calls == 0U);
}

TEST_CASE("fallout4.keyboard_bypass.rejects_invalid_patch_plan",
    "[unit][fallout4][keyboard_bypass]") {
    auto fixture = make_bypass_fixture();
    const auto target = fixture.target();
    TestScriptedBackend backend{.memory = &fixture.image, .base_address = target.image_base};

    SECTION("rejects writable PE sections") {
        const auto writable_sections =
            executable_sections(image_section_execute | image_section_read | image_section_write);
        const ControlMapPatchTarget writable_target{
            .image_base = target.image_base,
            .image_size = fixture.image.size(),
            .sections = writable_sections,
        };
        const auto report = apply_control_map_keyboard_bypass(fixture.plan,
            writable_target,
            backend,
            GameRuntime::ae_1_11_240);
        CHECK(report.status == PatchTransactionStatus::rejected_plan);
        CHECK(report.byte_state == PatchByteState::unknown);
    }

    SECTION("rejects duplicate patch RVAs") {
        auto duplicate_plan = fixture.plan;
        duplicate_plan.patch_rvas[1] = duplicate_plan.patch_rvas[0];
        CHECK(apply_control_map_keyboard_bypass(duplicate_plan,
                  target,
                  backend,
                  GameRuntime::ae_1_11_240)
                  .status == PatchTransactionStatus::rejected_plan);
    }

    SECTION("rejects overflowing image base") {
        const ControlMapPatchTarget overflow_target{
            .image_base = std::numeric_limits<std::uintptr_t>::max() - 10U,
            .image_size = fixture.image.size(),
            .sections = fixture.sections,
        };
        CHECK(apply_control_map_keyboard_bypass(fixture.plan,
                  overflow_target,
                  backend,
                  GameRuntime::ae_1_11_240)
                  .status == PatchTransactionStatus::rejected_plan);
    }

    CHECK(backend.read_calls == 0U);
    CHECK(backend.write_calls == 0U);
}

TEST_CASE("fallout4.keyboard_bypass.applies_and_rolls_back_og_single_gate",
    "[unit][fallout4][keyboard_bypass]") {
    constexpr std::uint32_t og_image_size = 0x1B30000U;
    std::vector<std::byte> image(og_image_size, std::byte{0xCCU});
    const auto og_signatures = control_map_gate_signatures(GameRuntime::og_1_10_163);
    std::ranges::transform(og_signatures[0].expected_window,
        image.begin() + static_cast<std::ptrdiff_t>(og_signatures[0].window_rva),
        [](std::uint8_t value) noexcept { return std::byte{value}; });
    const std::array sections{
        ImageSectionRange{
            .rva = text_section_rva,
            .size = og_image_size - text_section_rva,
            .characteristics = image_section_execute | image_section_read,
        },
    };
    const auto plan = plan_control_map_keyboard_bypass(image, sections, og_signatures);
    REQUIRE(plan.status == ControlMapPlanStatus::ready_to_patch);

    const auto image_base = reinterpret_cast<std::uintptr_t>(image.data());
    const ControlMapPatchTarget target{
        .image_base = image_base,
        .image_size = image.size(),
        .sections = sections,
    };

    TestScriptedBackend backend{.memory = &image, .base_address = image_base};
    backend.scripted_results[0] = BytePatchResult{
        .written = true,
        .cache_flushed = false,
        .protection_restored = true,
    };
    const auto failed = apply_control_map_keyboard_bypass(plan, target, backend, og_signatures);
    CHECK(failed.status == PatchTransactionStatus::write_failed_rolled_back);
    CHECK(failed.byte_state == PatchByteState::original);
    CHECK(image[0x1B29B2CU] == std::byte{original_ja_opcode});
}
