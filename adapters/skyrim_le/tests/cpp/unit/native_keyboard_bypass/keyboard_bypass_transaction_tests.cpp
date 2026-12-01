#include "common/native/byte_patch.hpp"
#include "common/native/pe_image.hpp"
#include "keyboard_bypass_test_support.hpp"
#include "native/keyboard_bypass_plan.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace {

using namespace inputnext::adapters::native;
using namespace skyrim_adapter::native;
using namespace skyrim_adapter::native::tests;

struct TransactionFixture final {
    std::vector<std::byte> image{std::vector<std::byte>(synthetic_image_size, std::byte{0xCCU})};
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

TransactionFixture make_transaction_fixture(
    std::uint32_t characteristics = image_section_execute | image_section_read) {
    TransactionFixture fixture{};
    fixture.sections = executable_sections(characteristics);
    write_gate_window(fixture.image, original_jne_opcode);
    fixture.plan = plan_control_map_keyboard_bypass(fixture.image, fixture.sections);
    REQUIRE(fixture.plan.status == ControlMapPlanStatus::ready_to_patch);
    return fixture;
}

} // namespace

TEST_CASE("skyrim_le.keyboard_bypass.applies_and_reapplies_idempotently",
    "[unit][skyrim_le][keyboard_bypass]") {
    const auto verify_apply = [](std::uint32_t characteristics) {
        auto fixture = make_transaction_fixture(characteristics);
        const auto target = fixture.target();
        TestScriptedBackend backend{.memory = &fixture.image, .base_address = target.image_base};

        const auto applied = apply_control_map_keyboard_bypass(fixture.plan, target, backend);
        REQUIRE(applied.status == PatchTransactionStatus::applied);
        CHECK(applied.byte_state == PatchByteState::patched);
        CHECK(applied.all_caches_flushed);
        CHECK(applied.all_protections_restored);
        CHECK(backend.write_calls == 1U);
        CHECK(fixture.image[0x00667192U] == std::byte{patched_jmp_opcode});
        CHECK(fixture.image[0x00667192U - 1U] == std::byte{0xC0U});
        CHECK(fixture.image[0x00667192U + 1U] == std::byte{0x11U});
        // Gate 1 remains untouched.
        CHECK(fixture.image[0x00666A33U] == std::byte{0xCCU});

        const auto stale_apply = apply_control_map_keyboard_bypass(fixture.plan, target, backend);
        CHECK(stale_apply.status == PatchTransactionStatus::already_patched);
        CHECK(stale_apply.byte_state == PatchByteState::patched);
        CHECK(backend.write_calls == 1U);

        const auto rescan = plan_control_map_keyboard_bypass(fixture.image, fixture.sections);
        REQUIRE(rescan.status == ControlMapPlanStatus::already_patched);
        const auto rescan_apply = apply_control_map_keyboard_bypass(rescan, target, backend);
        CHECK(rescan_apply.status == PatchTransactionStatus::already_patched);
        CHECK(rescan_apply.byte_state == PatchByteState::patched);
        CHECK(backend.write_calls == 1U);
    };

    SECTION("applies cleanly to readable executable sections") {
        verify_apply(image_section_execute | image_section_read);
    }

    SECTION("applies cleanly to writable executable sections") {
        verify_apply(image_section_execute | image_section_read | image_section_write);
    }
}

TEST_CASE("skyrim_le.keyboard_bypass.handles_write_failures",
    "[unit][skyrim_le][keyboard_bypass]") {
    auto fixture = make_transaction_fixture();
    const auto target = fixture.target();
    TestScriptedBackend backend{.memory = &fixture.image, .base_address = target.image_base};

    SECTION("clean write failure leaves original opcode intact") {
        backend.scripted_results[0] = BytePatchResult{
            .written = false,
            .cache_flushed = false,
            .protection_restored = true,
            .win32_error = 5U,
        };
        const auto report = apply_control_map_keyboard_bypass(fixture.plan, target, backend);
        CHECK(report.status == PatchTransactionStatus::write_failed_clean);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(report.apply_win32_error == 5U);
        CHECK(backend.write_calls == 1U);
        CHECK(fixture.image[0x00667192U] == std::byte{original_jne_opcode});
    }

    SECTION("cache flush failure rolls back original opcode cleanly") {
        backend.scripted_results[0] = BytePatchResult{
            .written = true,
            .cache_flushed = false,
            .protection_restored = true,
            .win32_error = 6U,
        };
        const auto report = apply_control_map_keyboard_bypass(fixture.plan, target, backend);
        CHECK(report.status == PatchTransactionStatus::write_failed_rolled_back);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(report.all_caches_flushed);
        CHECK(report.all_protections_restored);
        CHECK(report.apply_win32_error == 6U);
        REQUIRE(backend.write_calls == 2U);
        CHECK(backend.write_log[1].value == std::byte{original_jne_opcode});
        CHECK(fixture.image[0x00667192U] == std::byte{original_jne_opcode});
    }

    SECTION("rollback failure reports partial state without false recovery") {
        backend.scripted_results[0] = BytePatchResult{
            .written = true,
            .cache_flushed = false,
            .protection_restored = true,
            .win32_error = 6U,
        };
        backend.scripted_results[1] = BytePatchResult{
            .written = true,
            .cache_flushed = false,
            .protection_restored = false,
            .win32_error = 31U,
        };
        const auto report = apply_control_map_keyboard_bypass(fixture.plan, target, backend);
        CHECK(report.status == PatchTransactionStatus::write_failed_partial);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK_FALSE(report.all_caches_flushed);
        CHECK_FALSE(report.all_protections_restored);
        CHECK(report.apply_win32_error == 6U);
        CHECK(report.rollback_win32_error == 31U);
    }
}

TEST_CASE("skyrim_le.keyboard_bypass.rejects_invalid_apply_targets",
    "[unit][skyrim_le][keyboard_bypass]") {
    auto fixture = make_transaction_fixture();
    const auto target = fixture.target();
    TestScriptedBackend backend{.memory = &fixture.image, .base_address = target.image_base};

    SECTION("rejects non-applicable plans and tampered patch RVAs") {
        for (const auto bad_status :
            {ControlMapPlanStatus::invalid_image, ControlMapPlanStatus::signature_mismatch}) {
            auto bad_plan = fixture.plan;
            bad_plan.status = bad_status;
            const auto report = apply_control_map_keyboard_bypass(bad_plan, target, backend);
            CHECK(report.status == PatchTransactionStatus::rejected_plan);
            CHECK(report.byte_state == PatchByteState::unknown);
        }

        auto tampered = fixture.plan;
        tampered.patch_rva += 1U;
        CHECK(apply_control_map_keyboard_bypass(tampered, target, backend).status ==
              PatchTransactionStatus::rejected_plan);
    }

    SECTION("rejects invalid target geometry, protections, and pointer overflow") {
        auto null_base = target;
        null_base.image_base = 0U;
        CHECK(apply_control_map_keyboard_bypass(fixture.plan, null_base, backend).status ==
              PatchTransactionStatus::rejected_plan);

        auto empty_sections = target;
        empty_sections.sections = {};
        CHECK(apply_control_map_keyboard_bypass(fixture.plan, empty_sections, backend).status ==
              PatchTransactionStatus::rejected_plan);

        const auto non_exec_sections = executable_sections(image_section_read);
        auto non_exec_target = target;
        non_exec_target.sections = non_exec_sections;
        CHECK(apply_control_map_keyboard_bypass(fixture.plan, non_exec_target, backend).status ==
              PatchTransactionStatus::rejected_plan);

        auto overflow_target = target;
        overflow_target.image_base = std::numeric_limits<std::uintptr_t>::max() - 16U;
        CHECK(apply_control_map_keyboard_bypass(fixture.plan, overflow_target, backend).status ==
              PatchTransactionStatus::rejected_plan);
    }

    CHECK(backend.write_calls == 0U);
    CHECK(fixture.image[0x00667192U] == std::byte{original_jne_opcode});
}
