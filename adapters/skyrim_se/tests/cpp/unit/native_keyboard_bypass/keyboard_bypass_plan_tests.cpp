#include "keyboard_bypass_test_support.hpp"
#include "native/keyboard_bypass_plan.hpp"
#include "native/keyboard_bypass_scan.hpp"
#include "native/runtime_version.hpp"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace {

using namespace skyrim_adapter::native;
using namespace skyrim_adapter::native::tests;

} // namespace

TEST_CASE("skyrim_se.keyboard_bypass.admits_steam_gog_and_epic_layouts",
    "[unit][skyrim_se][keyboard_bypass]") {
    struct RuntimeCase {
        GameVersion version;
        std::uint32_t field_offset{};
    };

    constexpr std::array cases{
        RuntimeCase{.version = {.major = 1U, .minor = 5U, .patch = 97U, .build = 0U},
            .field_offset = 0x121U},
        RuntimeCase{.version = {.major = 1U, .minor = 6U, .patch = 1170U, .build = 0U},
            .field_offset = 0x129U},
        RuntimeCase{.version = {.major = 1U, .minor = 6U, .patch = 1179U, .build = 0U},
            .field_offset = 0x129U},
        RuntimeCase{.version = {.major = 1U, .minor = 6U, .patch = 659U, .build = 1U},
            .field_offset = 0x121U},
        RuntimeCase{.version = {.major = 1U, .minor = 6U, .patch = 1170U, .build = 1U},
            .field_offset = 0x129U},
        RuntimeCase{.version = {.major = 1U, .minor = 6U, .patch = 1179U, .build = 1U},
            .field_offset = 0x129U},
        RuntimeCase{.version = {.major = 1U, .minor = 6U, .patch = 678U, .build = 2U},
            .field_offset = 0x121U},
    };
    for (const auto& entry : cases) {
        CAPTURE(entry.version.major, entry.version.minor, entry.version.patch, entry.version.build);
        CHECK(is_supported_runtime(entry.version));
        CHECK(ignore_keyboard_mouse_offset(entry.version) == entry.field_offset);

        const auto code =
            make_scannable_code(static_cast<std::uint8_t>(entry.field_offset & 0xFFU));
        const auto plan = plan_code(code, entry.version);
        REQUIRE(plan.status == ControlMapPlanStatus::ready_to_patch);
        CHECK(plan.gates[0].patch_rva() == test_text_rva + scanned_window_offsets[0] + 27U);
        CHECK(plan.gates[1].patch_rva() == test_text_rva + scanned_window_offsets[1] + 28U);
    }

    CHECK(is_supported_runtime({.major = 1U, .minor = 7U, .patch = 104U, .build = 0U}));
    CHECK_FALSE(is_supported_runtime({.major = 1U, .minor = 6U, .patch = 678U, .build = 0U}));
    CHECK_FALSE(is_supported_runtime({.major = 1U, .minor = 6U, .patch = 1179U, .build = 2U}));
}

TEST_CASE("skyrim_se.keyboard_bypass.plans_exact_verified_sites",
    "[unit][skyrim_se][keyboard_bypass]") {
    const auto code = make_verified_code();
    const auto plan = plan_code(code);

    REQUIRE(plan.status == ControlMapPlanStatus::ready_to_patch);
    CHECK(plan.matched_count == required_gate_count);
    CHECK(plan.gates[0].patch_rva() == 0x00CEF731U);
    CHECK(plan.gates[1].patch_rva() == 0x00CF110BU);
    CHECK(plan.gates[0].observed_opcode == original_ja_opcode);
    CHECK(plan.gates[1].observed_opcode == original_ja_opcode);
    CHECK(keyboard_gate_signatures[0].window_rva == 0x00CEF716U);
    CHECK(keyboard_gate_signatures[0].expected_window.size() == 34U);
    CHECK(keyboard_gate_signatures[0].patch_offset == 27U);
    CHECK(keyboard_gate_signatures[1].window_rva == 0x00CF10EFU);
    CHECK(keyboard_gate_signatures[1].expected_window.size() == 37U);
    CHECK(keyboard_gate_signatures[1].patch_offset == 28U);
}

TEST_CASE("skyrim_se.keyboard_bypass.rejects_unsupported_version_before_reading_code",
    "[unit][skyrim_se][keyboard_bypass]") {
    const auto code = make_verified_code();
    const auto plan =
        plan_code(code, GameVersion{.major = 1U, .minor = 7U, .patch = 104U, .build = 1U});

    CHECK(plan.status == ControlMapPlanStatus::unsupported_version);
    CHECK(plan.matched_count == 0U);
}

TEST_CASE("skyrim_se.keyboard_bypass.recognizes_already_patched_sites",
    "[unit][skyrim_se][keyboard_bypass]") {
    auto code = make_verified_code();
    for (std::size_t index = 0U; index < required_gate_count; ++index) {
        const auto patch_offset =
            signature_offset(index) + keyboard_gate_signatures[index].patch_offset;
        code[patch_offset] = std::byte{patched_jne_opcode};
    }

    const auto plan = plan_code(code);
    REQUIRE(plan.status == ControlMapPlanStatus::already_patched);
    CHECK(plan.matched_count == required_gate_count);
    CHECK(plan.gates[0].observed_opcode == patched_jne_opcode);
    CHECK(plan.gates[1].observed_opcode == patched_jne_opcode);
}

TEST_CASE("skyrim_se.keyboard_bypass.rejects_mismatched_or_mixed_sites",
    "[unit][skyrim_se][keyboard_bypass]") {
    SECTION("requires every byte around both patch opcodes to match") {
        auto code = make_verified_code();
        code[signature_offset(0U) + 26U] ^= std::byte{0x01U};
        CHECK(plan_code(code).status == ControlMapPlanStatus::signature_mismatch);
    }

    SECTION("accepts no mixed original and patched state") {
        auto code = make_verified_code();
        const auto second_patch = signature_offset(1U) + keyboard_gate_signatures[1].patch_offset;
        code[second_patch] = std::byte{patched_jne_opcode};
        CHECK(plan_code(code).status == ControlMapPlanStatus::unexpected_site_state);
    }

    SECTION("rejects an unexpected patch opcode") {
        auto code = make_verified_code();
        const auto first_patch = signature_offset(0U) + keyboard_gate_signatures[0].patch_offset;
        code[first_patch] = std::byte{0x90U};
        CHECK(plan_code(code).status == ControlMapPlanStatus::signature_mismatch);
    }
}

TEST_CASE("skyrim_se.keyboard_bypass.rejects_incomplete_or_misaligned_code_geometry",
    "[unit][skyrim_se][keyboard_bypass]") {
    const auto code = make_verified_code();

    CHECK(plan_control_map_keyboard_bypass(
              ControlMapCodeView{
                  .code_bytes = std::span<const std::byte>{code.data(), 0x1000U},
                  .code_rva = test_text_rva,
                  .version = verified_keyboard_bypass_version,
              })
              .status == ControlMapPlanStatus::invalid_image);

    CHECK(plan_control_map_keyboard_bypass(ControlMapCodeView{
                                               .code_bytes = code,
                                               .code_rva = test_text_rva + 1U,
                                               .version = verified_keyboard_bypass_version,
                                           })
              .status == ControlMapPlanStatus::signature_mismatch);
}

TEST_CASE("skyrim_se.keyboard_bypass.rejects_unreliable_signature_matches",
    "[unit][skyrim_se][keyboard_bypass]") {
    constexpr GameVersion gog_runtime{.major = 1U, .minor = 6U, .patch = 1170U, .build = 1U};
    auto code = make_scannable_code(0x29U);

    SECTION("the directly verified build uses its pinned sites") {
        CHECK(plan_code(code).status == ControlMapPlanStatus::signature_mismatch);
    }

    SECTION("both flags must use the runtime layout") {
        code[scanned_window_offsets[0] + 2U] ^= std::byte{0x01U};
        CHECK(plan_code(code, gog_runtime).status == ControlMapPlanStatus::unexpected_site_count);
    }

    SECTION("both branches must converge") {
        code[scanned_window_offsets[1] + 29U] ^= std::byte{0x01U};
        CHECK(plan_code(code, gog_runtime).status == ControlMapPlanStatus::unexpected_site_count);
    }

    SECTION("a possible REX prefix must agree with the keyboard comparison") {
        code[scanned_window_offsets[0] - 1U] = std::byte{0x49U};
        CHECK(plan_code(code, gog_runtime).status == ControlMapPlanStatus::unexpected_site_count);
    }

    SECTION("an address-size override can change the guard operand") {
        code[scanned_window_offsets[0] - 1U] = std::byte{0x67U};
        CHECK(plan_code(code, gog_runtime).status == ControlMapPlanStatus::unexpected_site_count);
    }

    SECTION("a verified CMP and JE predecessor forms part of the captured window") {
        constexpr std::array<std::uint8_t, 5> predecessor{0x41U, 0x3BU, 0xC1U, 0x74U, 0x4BU};
        const auto begin = scanned_window_offsets[1] - predecessor.size();
        write_bytes(code, begin, predecessor);
        const auto plan = plan_code(code, gog_runtime);
        REQUIRE(plan.status == ControlMapPlanStatus::ready_to_patch);
        CHECK(plan.gates[1].window_rva == test_text_rva + begin);
    }

    SECTION("a third candidate prevents installation") {
        constexpr auto third_window = 0x2200U;
        const auto first_window = std::span{code}.subspan(scanned_window_offsets[0], 34U);
        std::ranges::copy(first_window, code.data() + third_window);
        const auto plan = plan_code(code, gog_runtime);
        CHECK(plan.status == ControlMapPlanStatus::unexpected_site_count);
        CHECK(plan.matched_count == 3U);
    }

    SECTION("the two sites must have the same patch state") {
        code[scanned_window_offsets[1] + 28U] = std::byte{patched_jne_opcode};
        CHECK(plan_code(code, gog_runtime).status == ControlMapPlanStatus::unexpected_site_state);
    }
}
