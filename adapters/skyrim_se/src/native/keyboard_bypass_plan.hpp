#pragma once

#include "common/native/byte_patch.hpp"
#include "common/native/byte_patch_transaction.hpp"
#include "native/keyboard_bypass_scan.hpp"
#include "native/runtime_version.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace skyrim_adapter::native {

inline constexpr GameVersion verified_keyboard_bypass_version{
    .major = 1U,
    .minor = 7U,
    .patch = 104U,
    .build = 0U,
};

[[nodiscard]] constexpr std::uint32_t ignore_keyboard_mouse_offset(GameVersion version) noexcept {
    // ControlMap's runtime data moves by eight bytes starting in 1.6.1130.
    constexpr GameVersion revised_layout{.major = 1U, .minor = 6U, .patch = 1130U, .build = 0U};
    return version >= revised_layout ? 0x129U : 0x121U;
}

inline constexpr std::size_t required_gate_count = 2U;
inline constexpr std::size_t max_gate_window_bytes = 64U;

struct ControlMapGateSignature {
    std::uint32_t window_rva{};
    std::uint8_t patch_offset{};
    std::span<const std::uint8_t> expected_window;

    [[nodiscard]] constexpr std::uint32_t patch_rva() const noexcept {
        return window_rva + patch_offset;
    }
};

namespace detail {

// Verified SkyrimSE.exe 1.7.104.0 windows. The branch byte at site_1_patch_offset
// and site_2_patch_offset is the only byte accepted in either its original or patched state.
inline constexpr auto site_1_window = std::to_array<std::uint8_t>({
    0x80U,
    0xB8U,
    0x2AU,
    0x01U,
    0x00U,
    0x00U,
    0x00U,
    0x74U,
    0x05U,
    0xF6U,
    0xC1U,
    0x04U,
    0x75U,
    0x64U,
    0x80U,
    0xB8U,
    0x29U,
    0x01U,
    0x00U,
    0x00U,
    0x00U,
    0x74U,
    0x3CU,
    0x41U,
    0x83U,
    0xFCU,
    0x01U,
    0x77U,
    0x36U,
    0x83U,
    0xF9U,
    0xFFU,
    0x75U,
    0x50U,
});
inline constexpr std::uint8_t site_1_patch_offset = 27U;

inline constexpr auto site_2_window = std::to_array<std::uint8_t>({
    0x80U,
    0xB9U,
    0x2AU,
    0x01U,
    0x00U,
    0x00U,
    0x00U,
    0x74U,
    0x06U,
    0x41U,
    0xF6U,
    0xC1U,
    0x04U,
    0x75U,
    0x39U,
    0x80U,
    0xB9U,
    0x29U,
    0x01U,
    0x00U,
    0x00U,
    0x00U,
    0x74U,
    0x0EU,
    0x41U,
    0x83U,
    0xF8U,
    0x01U,
    0x77U,
    0x08U,
    0x41U,
    0x83U,
    0xF9U,
    0xFFU,
    0x0FU,
    0x94U,
    0xC0U,
});
inline constexpr std::uint8_t site_2_patch_offset = 28U;

static_assert(site_1_window.size() == 34U);
static_assert(site_1_window[site_1_patch_offset] == original_ja_opcode);
static_assert(site_2_window.size() == 37U);
static_assert(site_2_window[site_2_patch_offset] == original_ja_opcode);

} // namespace detail

inline constexpr std::array<ControlMapGateSignature, required_gate_count> keyboard_gate_signatures{
    ControlMapGateSignature{
        .window_rva = 0x00CEF716U,
        .patch_offset = detail::site_1_patch_offset,
        .expected_window = detail::site_1_window,
    },
    ControlMapGateSignature{
        .window_rva = 0x00CF10EFU,
        .patch_offset = detail::site_2_patch_offset,
        .expected_window = detail::site_2_window,
    },
};

enum class ControlMapPlanStatus : std::uint8_t {
    ready_to_patch,
    already_patched,
    unsupported_version,
    invalid_image,
    signature_mismatch,
    unexpected_site_count,
    unexpected_site_state,
};

struct ControlMapGate {
    std::uint32_t window_rva{};
    std::uint8_t window_size{};
    std::uint8_t patch_offset{};
    std::uint8_t observed_opcode{};
    std::array<std::uint8_t, max_gate_window_bytes> expected_window{};

    [[nodiscard]] constexpr std::uint32_t patch_rva() const noexcept {
        return window_rva + patch_offset;
    }
};

struct ControlMapBypassPlan {
    GameVersion version{};
    ControlMapPlanStatus status{ControlMapPlanStatus::invalid_image};
    std::array<ControlMapGate, required_gate_count> gates{};
    std::size_t matched_count{};
};

struct ControlMapCodeView {
    std::span<const std::byte> code_bytes;
    std::uint32_t code_rva{};
    GameVersion version{};
};

struct ControlMapPatchTarget {
    std::uintptr_t code_base_address{};
    std::uint32_t code_rva{};
    std::size_t code_size{};
};

struct CodeRvaRange {
    std::uint32_t rva{};
    std::size_t size{};

    [[nodiscard]] constexpr bool contains(CodeRvaRange window) const noexcept {
        if (window.rva < rva || window.size == 0U) {
            return false;
        }
        const std::size_t offset = window.rva - rva;
        return offset <= size && window.size <= size - offset;
    }
};

namespace detail {

// Callers validate the window and its branch offset first.
[[nodiscard]] inline ControlMapGate capture_gate(std::span<const std::byte> window,
    std::uint32_t window_rva,
    std::size_t patch_offset) noexcept {
    ControlMapGate gate{
        .window_rva = window_rva,
        .window_size = static_cast<std::uint8_t>(window.size()),
        .patch_offset = static_cast<std::uint8_t>(patch_offset),
        .observed_opcode = byte_at(window, patch_offset),
    };
    std::ranges::transform(window, gate.expected_window.begin(), [](std::byte byte) noexcept {
        return std::to_integer<std::uint8_t>(byte);
    });
    gate.expected_window[patch_offset] = original_ja_opcode;
    return gate;
}

[[nodiscard]] inline bool matches_exact_window(std::span<const std::byte> window,
    const ControlMapGateSignature& signature) noexcept {
    const auto opcode = byte_at(window, signature.patch_offset);
    if (opcode != original_ja_opcode && opcode != patched_jne_opcode) {
        return false;
    }
    for (std::size_t offset = 0U; offset < window.size(); ++offset) {
        if (offset != signature.patch_offset &&
            byte_at(window, offset) != signature.expected_window[offset]) {
            return false;
        }
    }
    return true;
}

inline void scan_control_map_gates(const ControlMapCodeView& target,
    ControlMapBypassPlan& plan) noexcept {
    const auto code = target.code_bytes;
    const auto field_offset = ignore_keyboard_mouse_offset(target.version);
    for (std::size_t offset = 0U; offset < code.size(); ++offset) {
        const auto match = match_gate_at(code, offset, field_offset);
        if (!match) {
            continue;
        }
        const std::size_t window_size = match->window_end - match->window_begin;
        if (window_size > max_gate_window_bytes) {
            continue;
        }
        const auto branch_rva = target.code_rva + static_cast<std::uint32_t>(match->branch_offset);
        const auto captured = std::span{plan.gates}.first(plan.matched_count);
        if (std::ranges::any_of(captured, [branch_rva](const ControlMapGate& gate) noexcept {
                return gate.patch_rva() == branch_rva;
            })) {
            continue;
        }
        if (plan.matched_count == required_gate_count) {
            ++plan.matched_count;
            return;
        }
        plan.gates[plan.matched_count++] =
            capture_gate(code.subspan(match->window_begin, window_size),
                target.code_rva + static_cast<std::uint32_t>(match->window_begin),
                match->branch_offset - match->window_begin);
    }
}

} // namespace detail

/// The verified build uses exact signatures. Other admitted builds require two unique gates.
[[nodiscard]] inline ControlMapBypassPlan plan_control_map_keyboard_bypass(
    const ControlMapCodeView& target) noexcept {
    ControlMapBypassPlan plan{.version = target.version};
    if (!is_supported_runtime(target.version)) {
        plan.status = ControlMapPlanStatus::unsupported_version;
        return plan;
    }
    if (target.code_bytes.empty() ||
        target.code_bytes.size() > std::numeric_limits<std::uint32_t>::max() - target.code_rva) {
        return plan;
    }

    if (target.version == verified_keyboard_bypass_version) {
        static_assert(keyboard_gate_signatures.size() == ControlMapBypassPlan{}.gates.size());
        const CodeRvaRange text{.rva = target.code_rva, .size = target.code_bytes.size()};
        for (std::size_t index = 0U; index < keyboard_gate_signatures.size(); ++index) {
            const auto& signature = keyboard_gate_signatures[index];
            if (!text.contains(
                    {.rva = signature.window_rva, .size = signature.expected_window.size()})) {
                return plan;
            }
            const auto window = target.code_bytes.subspan(signature.window_rva - target.code_rva,
                signature.expected_window.size());
            if (!detail::matches_exact_window(window, signature)) {
                plan.status = ControlMapPlanStatus::signature_mismatch;
                return plan;
            }
            plan.gates[index] =
                detail::capture_gate(window, signature.window_rva, signature.patch_offset);
            ++plan.matched_count;
        }
    } else {
        detail::scan_control_map_gates(target, plan);
    }

    if (plan.matched_count != required_gate_count) {
        plan.status = ControlMapPlanStatus::unexpected_site_count;
        return plan;
    }
    const auto& first = plan.gates[0];
    const auto& second = plan.gates[1];
    if (first.window_rva + first.window_size > second.window_rva ||
        first.observed_opcode != second.observed_opcode) {
        plan.status = ControlMapPlanStatus::unexpected_site_state;
        return plan;
    }
    plan.status = first.observed_opcode == original_ja_opcode
                      ? ControlMapPlanStatus::ready_to_patch
                      : ControlMapPlanStatus::already_patched;
    return plan;
}

/// Install during plugin load while the target code and page protections are stable and no
/// thread executes the patch sites. See apply_byte_patch_transaction for the full preconditions.
template <inputnext::adapters::native::BytePatchBackend Backend>
[[nodiscard]] inputnext::adapters::native::PatchTransactionReport apply_control_map_keyboard_bypass(
    const ControlMapBypassPlan& plan,
    ControlMapPatchTarget target,
    Backend& backend) noexcept {
    using inputnext::adapters::native::apply_byte_patch_transaction;
    using inputnext::adapters::native::BytePatchTarget;
    using inputnext::adapters::native::ByteWindowView;
    using inputnext::adapters::native::ExecutableCodeRange;
    using inputnext::adapters::native::PatchTransactionMode;
    using inputnext::adapters::native::PatchTransactionReport;

    const bool already_patched = plan.status == ControlMapPlanStatus::already_patched;
    if ((!already_patched && plan.status != ControlMapPlanStatus::ready_to_patch) ||
        !is_supported_runtime(plan.version) || plan.matched_count != required_gate_count ||
        target.code_base_address == 0U || target.code_size == 0U ||
        target.code_size > std::numeric_limits<std::uint32_t>::max() - target.code_rva ||
        target.code_base_address > std::numeric_limits<std::uintptr_t>::max() - target.code_size) {
        return PatchTransactionReport{};
    }

    const CodeRvaRange text{.rva = target.code_rva, .size = target.code_size};
    const auto expected_opcode = already_patched ? patched_jne_opcode : original_ja_opcode;
    std::array<BytePatchTarget, required_gate_count> targets{};
    std::array<ByteWindowView, required_gate_count> windows{};
    for (std::size_t index = 0U; index < required_gate_count; ++index) {
        const auto& gate = plan.gates[index];
        if (gate.window_size > gate.expected_window.size() ||
            gate.patch_offset >= gate.window_size || gate.observed_opcode != expected_opcode ||
            !text.contains({.rva = gate.window_rva, .size = gate.window_size})) {
            return PatchTransactionReport{};
        }

        auto expected =
            std::span<const std::uint8_t>{gate.expected_window.data(), gate.window_size};
        if (plan.version == verified_keyboard_bypass_version) {
            const auto& signature = keyboard_gate_signatures[index];
            if (gate.window_rva != signature.window_rva ||
                gate.patch_offset != signature.patch_offset ||
                gate.window_size != signature.expected_window.size()) {
                return PatchTransactionReport{};
            }
            expected = signature.expected_window;
        }

        const std::uintptr_t window_address =
            target.code_base_address + (gate.window_rva - target.code_rva);
        targets[index] = BytePatchTarget{
            .address = window_address + gate.patch_offset,
            .expected_original = std::byte{original_ja_opcode},
            .patched_value = std::byte{patched_jne_opcode},
        };
        windows[index] = ByteWindowView{
            .base_address = window_address,
            .expected_bytes = expected,
            .patch_offset = gate.patch_offset,
        };
    }

    const auto mode = already_patched ? PatchTransactionMode::verify_already_patched
                                      : PatchTransactionMode::apply_patch;
    return apply_byte_patch_transaction(targets,
        windows,
        ExecutableCodeRange{.base_address = target.code_base_address, .size = target.code_size},
        backend,
        mode);
}

} // namespace skyrim_adapter::native
