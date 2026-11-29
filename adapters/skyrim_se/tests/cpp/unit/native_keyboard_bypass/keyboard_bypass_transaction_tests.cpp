#include "common/native/byte_patch.hpp"
#include "keyboard_bypass_test_support.hpp"
#include "native/keyboard_bypass_plan.hpp"
#include "native/keyboard_bypass_scan.hpp"
#include "native/runtime_version.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace {

using namespace inputnext::adapters::native;
using namespace skyrim_adapter::native;
using namespace skyrim_adapter::native::tests;

struct TransactionFixture final {
    std::vector<std::byte> code{make_verified_code()};
    ControlMapBypassPlan plan{plan_code(code)};

    [[nodiscard]] std::uintptr_t code_base_address() const noexcept {
        return reinterpret_cast<std::uintptr_t>(code.data());
    }

    [[nodiscard]] ControlMapPatchTarget target() const noexcept {
        return ControlMapPatchTarget{
            .code_base_address = code_base_address(),
            .code_rva = test_text_rva,
            .code_size = code.size(),
        };
    }
};

void set_opcode(std::vector<std::byte>& code, std::size_t index, std::uint8_t value) {
    code[signature_offset(index) + keyboard_gate_signatures[index].patch_offset] = std::byte{value};
}

} // namespace

TEST_CASE("skyrim_se.keyboard_bypass.handles_write_failures",
    "[unit][skyrim_se][keyboard_bypass]") {
    auto fixture = TransactionFixture{};
    const auto target = fixture.target();
    TestScriptedBackend backend{.memory = &fixture.code, .base_address = target.code_base_address};

    SECTION("clean write failure leaves both original bytes untouched") {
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
        CHECK(fixture.code[signature_offset(0U) + keyboard_gate_signatures[0].patch_offset] ==
              std::byte{original_ja_opcode});
    }

    SECTION("post-write failure rolls back both verified sites") {
        backend.scripted_results[0] = BytePatchResult{
            .written = true,
            .cache_flushed = true,
            .protection_restored = true,
        };
        backend.scripted_results[1] = BytePatchResult{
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
        REQUIRE(backend.write_calls == 4U);
        CHECK(backend.write_log[0].site_index == 0U);
        CHECK(backend.write_log[1].site_index == 1U);
        CHECK(backend.write_log[2].site_index == 1U);
        CHECK(backend.write_log[2].value == std::byte{original_ja_opcode});
        CHECK(backend.write_log[3].site_index == 0U);
        CHECK(backend.write_log[3].value == std::byte{original_ja_opcode});
        CHECK(fixture.code[signature_offset(0U) + keyboard_gate_signatures[0].patch_offset] ==
              std::byte{original_ja_opcode});
        CHECK(fixture.code[signature_offset(1U) + keyboard_gate_signatures[1].patch_offset] ==
              std::byte{original_ja_opcode});
    }
}

TEST_CASE("skyrim_se.keyboard_bypass.reports_incomplete_rollback",
    "[unit][skyrim_se][keyboard_bypass]") {
    auto fixture = TransactionFixture{};
    const auto target = fixture.target();
    TestScriptedBackend backend{.memory = &fixture.code, .base_address = target.code_base_address};

    SECTION("reports degraded page protection after rollback") {
        backend.scripted_results[0] = BytePatchResult{
            .written = true,
            .cache_flushed = true,
            .protection_restored = false,
        };
        backend.scripted_results[1] = BytePatchResult{
            .written = true,
            .cache_flushed = true,
            .protection_restored = false,
            .win32_error = 5U,
        };
        const auto report = apply_control_map_keyboard_bypass(fixture.plan, target, backend);
        CHECK(report.status == PatchTransactionStatus::write_failed_partial);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(report.all_caches_flushed);
        CHECK_FALSE(report.all_protections_restored);
        CHECK(report.rollback_win32_error == 5U);
        CHECK(backend.active_protection[0] == 0x40U);
    }

    SECTION("reports mixed bytes when a rollback write fails") {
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
        const auto report = apply_control_map_keyboard_bypass(fixture.plan, target, backend);
        CHECK(report.status == PatchTransactionStatus::write_failed_partial);
        CHECK(report.byte_state == PatchByteState::mixed);
        CHECK(fixture.code[signature_offset(0U) + keyboard_gate_signatures[0].patch_offset] ==
              std::byte{patched_jne_opcode});
        CHECK(fixture.code[signature_offset(1U) + keyboard_gate_signatures[1].patch_offset] ==
              std::byte{original_ja_opcode});
    }
}

TEST_CASE("skyrim_se.keyboard_bypass.revalidates_live_code", "[unit][skyrim_se][keyboard_bypass]") {
    auto fixture = TransactionFixture{};
    const auto target = fixture.target();
    TestScriptedBackend backend{.memory = &fixture.code, .base_address = target.code_base_address};

    SECTION("external patch-byte change aborts before writes") {
        set_opcode(fixture.code, 0U, 0x90U);
        const auto report = apply_control_map_keyboard_bypass(fixture.plan, target, backend);
        CHECK(report.status == PatchTransactionStatus::verification_failed);
        CHECK(report.byte_state == PatchByteState::unknown);
        CHECK(backend.write_calls == 0U);
    }

    SECTION("external neighbor-byte change aborts before writes") {
        fixture.code[signature_offset(0U) + keyboard_gate_signatures[0].patch_offset + 1U] =
            std::byte{0x44U};
        const auto report = apply_control_map_keyboard_bypass(fixture.plan, target, backend);
        CHECK(report.status == PatchTransactionStatus::verification_failed);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(backend.write_calls == 0U);
    }
}

TEST_CASE("skyrim_se.keyboard_bypass.revalidates_already_patched_plan",
    "[unit][skyrim_se][keyboard_bypass]") {
    auto fixture = TransactionFixture{};
    auto patched_copy = fixture.code;
    set_opcode(patched_copy, 0U, patched_jne_opcode);
    set_opcode(patched_copy, 1U, patched_jne_opcode);
    const auto patched_plan = plan_code(patched_copy);
    REQUIRE(patched_plan.status == ControlMapPlanStatus::already_patched);

    TestScriptedBackend backend{.memory = &fixture.code,
        .base_address = fixture.target().code_base_address};
    const auto report = apply_control_map_keyboard_bypass(patched_plan, fixture.target(), backend);
    CHECK(report.status == PatchTransactionStatus::verification_failed);
    CHECK(report.byte_state == PatchByteState::original);
    CHECK(backend.write_calls == 0U);
    CHECK(fixture.code[signature_offset(0U) + keyboard_gate_signatures[0].patch_offset] ==
          std::byte{original_ja_opcode});
}

TEST_CASE("skyrim_se.keyboard_bypass.is_idempotent_and_rejects_invalid_plans",
    "[unit][skyrim_se][keyboard_bypass]") {
    auto fixture = TransactionFixture{};
    const auto target = fixture.target();
    TestScriptedBackend backend{.memory = &fixture.code, .base_address = target.code_base_address};

    SECTION("a second apply confirms the current patched state") {
        const auto first = apply_control_map_keyboard_bypass(fixture.plan, target, backend);
        REQUIRE(first.status == PatchTransactionStatus::applied);
        const auto second = apply_control_map_keyboard_bypass(fixture.plan, target, backend);
        CHECK(second.status == PatchTransactionStatus::already_patched);
        CHECK(second.byte_state == PatchByteState::patched);
    }

    SECTION("rejects duplicate plan sites") {
        auto duplicate_plan = fixture.plan;
        duplicate_plan.gates[1] = duplicate_plan.gates[0];
        CHECK(apply_control_map_keyboard_bypass(duplicate_plan, target, backend).status ==
              PatchTransactionStatus::rejected_plan);
    }

    SECTION("rejects a text range that excludes a signature window") {
        const ControlMapPatchTarget small_range{
            .code_base_address = target.code_base_address,
            .code_rva = test_text_rva,
            .code_size = 0x1000U,
        };
        CHECK(apply_control_map_keyboard_bypass(fixture.plan, small_range, backend).status ==
              PatchTransactionStatus::rejected_plan);
    }

    SECTION("rejects an overflowing target address range") {
        const ControlMapPatchTarget overflow_range{
            .code_base_address = std::numeric_limits<std::uintptr_t>::max() - 10U,
            .code_rva = test_text_rva,
            .code_size = test_text_size,
        };
        CHECK(apply_control_map_keyboard_bypass(fixture.plan, overflow_range, backend).status ==
              PatchTransactionStatus::rejected_plan);
    }
}

TEST_CASE("skyrim_se.keyboard_bypass.applies_and_rechecks_a_gog_plan",
    "[unit][skyrim_se][keyboard_bypass]") {
    constexpr GameVersion gog_runtime{.major = 1U, .minor = 6U, .patch = 659U, .build = 1U};
    auto code = make_scannable_code(0x21U);
    const auto plan = plan_code(code, gog_runtime);
    REQUIRE(plan.status == ControlMapPlanStatus::ready_to_patch);
    const auto base = reinterpret_cast<std::uintptr_t>(code.data());
    const ControlMapPatchTarget target{
        .code_base_address = base,
        .code_rva = test_text_rva,
        .code_size = code.size(),
    };
    TestScriptedBackend backend{.memory = &code, .base_address = base};

    SECTION("installs both discovered sites and recognizes a patched executable") {
        const auto result = apply_control_map_keyboard_bypass(plan, target, backend);
        REQUIRE(result.status == PatchTransactionStatus::applied);
        CHECK(backend.write_calls == 2U);
        CHECK(plan_code(code, gog_runtime).status == ControlMapPlanStatus::already_patched);
    }

    SECTION("rejects any change to a captured window before the first write") {
        code[scanned_window_offsets[1] - 1U] = std::byte{0x49U};
        CHECK(apply_control_map_keyboard_bypass(plan, target, backend).status ==
              PatchTransactionStatus::verification_failed);
        CHECK(backend.write_calls == 0U);
    }
}
