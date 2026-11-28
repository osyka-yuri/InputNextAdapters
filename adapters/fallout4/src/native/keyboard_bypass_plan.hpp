#pragma once

#include "common/native/byte_patch.hpp"
#include "common/native/byte_patch_transaction.hpp"
#include "common/native/pe_image.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace fallout4_adapter::native {

inline constexpr std::size_t required_gate_count = 2U;
inline constexpr std::uint8_t original_ja_opcode = 0x77U;
inline constexpr std::uint8_t patched_jne_opcode = 0x75U;

struct ControlMapGateSignature {
    std::uintptr_t window_rva{};
    std::size_t patch_offset{};
    std::span<const std::uint8_t> expected_window;

    [[nodiscard]] constexpr std::uintptr_t patch_rva() const noexcept {
        return window_rva + patch_offset;
    }
};

enum class ControlMapPlanStatus : std::uint8_t {
    ready_to_patch,
    already_patched,
    invalid_image,
    signature_mismatch,
    unexpected_site_state,
};

struct ControlMapBypassPlan {
    ControlMapPlanStatus status{ControlMapPlanStatus::invalid_image};
    std::array<std::uintptr_t, required_gate_count> patch_rvas{};
};

struct ControlMapPatchTarget {
    std::uintptr_t image_base{};
    std::size_t image_size{};
    std::span<const inputnext::adapters::native::ImageSectionRange> sections;
};

namespace detail {

// Verified Fallout4.exe 1.11.240.0 `ControlMap` site 1 (RVA 0x166F663..+21, patch RVA 0x166F670):
//   41 80 BD 41 01 00 00 00   cmp byte ptr [r13+141h], 0
//   74 0D                     je  +0Dh
//   83 FF 01                  cmp edi, 1
//   77 08                     ja  +08h   ; byte [13] -> 0x75 (jne)
//   83 FA FF                  cmp edx, -1
//   0F 94 C0                  sete al
inline constexpr std::array<std::uint8_t, 21> gate_1_window{
    0x41U,
    0x80U,
    0xBDU,
    0x41U,
    0x01U,
    0x00U,
    0x00U,
    0x00U,
    0x74U,
    0x0DU,
    0x83U,
    0xFFU,
    0x01U,
    0x77U,
    0x08U,
    0x83U,
    0xFAU,
    0xFFU,
    0x0FU,
    0x94U,
    0xC0U,
};

// Verified Fallout4.exe 1.11.240.0 `ControlMap` site 2 (RVA 0x1670B27..+20, patch RVA 0x1670B33):
//   80 BF 41 01 00 00 00      cmp byte ptr [rdi+141h], 0
//   74 1B                     je  +1Bh
//   83 FE 01                  cmp esi, 1
//   77 16                     ja  +16h   ; byte [12] -> 0x75 (jne)
//   83 FA FF                  cmp edx, -1
//   0F 94 C0                  sete al
inline constexpr std::array<std::uint8_t, 20> gate_2_window{
    0x80U,
    0xBFU,
    0x41U,
    0x01U,
    0x00U,
    0x00U,
    0x00U,
    0x74U,
    0x1BU,
    0x83U,
    0xFEU,
    0x01U,
    0x77U,
    0x16U,
    0x83U,
    0xFAU,
    0xFFU,
    0x0FU,
    0x94U,
    0xC0U,
};

enum class SiteMatchState : std::uint8_t { mismatch, original_ja, patched_jne };

[[nodiscard]] inline SiteMatchState inspect_site_window(std::span<const std::byte> image,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    const ControlMapGateSignature& site) noexcept {
    if (site.expected_window.empty() || site.patch_offset >= site.expected_window.size() ||
        image.size() > std::numeric_limits<std::uint32_t>::max()) {
        return SiteMatchState::mismatch;
    }
    const auto image_size_u32 = static_cast<std::uint32_t>(image.size());
    if (!inputnext::adapters::native::section_contains_rva(sections,
            image_size_u32,
            site.window_rva,
            static_cast<std::uint32_t>(site.expected_window.size()),
            inputnext::adapters::native::PeAddressKind::code)) {
        return SiteMatchState::mismatch;
    }

    const auto window_begin = static_cast<std::size_t>(site.window_rva);
    std::uint8_t observed_gate{};
    for (std::size_t index = 0U; index < site.expected_window.size(); ++index) {
        const auto actual = std::to_integer<std::uint8_t>(image[window_begin + index]);
        if (index == site.patch_offset) {
            if (actual != original_ja_opcode && actual != patched_jne_opcode) {
                return SiteMatchState::mismatch;
            }
            observed_gate = actual;
            continue;
        }
        if (actual != site.expected_window[index]) {
            return SiteMatchState::mismatch;
        }
    }
    return observed_gate == patched_jne_opcode ? SiteMatchState::patched_jne
                                               : SiteMatchState::original_ja;
}

} // namespace detail

inline constexpr std::array<ControlMapGateSignature, required_gate_count> keyboard_gate_signatures{
    ControlMapGateSignature{
        .window_rva = 0x166F663U,
        .patch_offset = 13U,
        .expected_window = detail::gate_1_window,
    },
    ControlMapGateSignature{
        .window_rva = 0x1670B27U,
        .patch_offset = 12U,
        .expected_window = detail::gate_2_window,
    },
};

/// Rejects writable or out-of-section code windows.
[[nodiscard]] inline ControlMapBypassPlan plan_control_map_keyboard_bypass(
    std::span<const std::byte> image,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections) noexcept {
    ControlMapBypassPlan plan{};
    if (image.empty() || sections.empty() ||
        image.size() > std::numeric_limits<std::uint32_t>::max()) {
        return plan;
    }

    std::array<detail::SiteMatchState, required_gate_count> states{};
    for (std::size_t index = 0U; index < required_gate_count; ++index) {
        const auto& signature = keyboard_gate_signatures[index];
        plan.patch_rvas[index] = signature.patch_rva();
        states[index] = detail::inspect_site_window(image, sections, signature);
        if (states[index] == detail::SiteMatchState::mismatch) {
            plan.status = ControlMapPlanStatus::signature_mismatch;
            return plan;
        }
    }

    if (states[0] == detail::SiteMatchState::original_ja &&
        states[1] == detail::SiteMatchState::original_ja) {
        plan.status = ControlMapPlanStatus::ready_to_patch;
    } else if (states[0] == detail::SiteMatchState::patched_jne &&
               states[1] == detail::SiteMatchState::patched_jne) {
        plan.status = ControlMapPlanStatus::already_patched;
    } else {
        plan.status = ControlMapPlanStatus::unexpected_site_state;
    }
    return plan;
}

/// Install during plugin load while the target code and page protections are stable and no
/// thread executes the patch sites. See apply_byte_patch_transaction for the full preconditions.
template <inputnext::adapters::native::BytePatchBackend Backend>
[[nodiscard]] inputnext::adapters::native::PatchTransactionReport apply_control_map_keyboard_bypass(
    const ControlMapBypassPlan& plan,
    const ControlMapPatchTarget& target,
    Backend& backend) noexcept {
    using inputnext::adapters::native::apply_byte_patch_transaction;
    using inputnext::adapters::native::BytePatchTarget;
    using inputnext::adapters::native::ByteWindowView;
    using inputnext::adapters::native::ExecutableCodeRange;
    using inputnext::adapters::native::PatchByteState;
    using inputnext::adapters::native::PatchTransactionMode;
    using inputnext::adapters::native::PatchTransactionReport;
    using inputnext::adapters::native::PatchTransactionStatus;

    const bool applicable = plan.status == ControlMapPlanStatus::ready_to_patch ||
                            plan.status == ControlMapPlanStatus::already_patched;
    if (!applicable || target.image_base == 0U || target.image_size == 0U ||
        target.image_size > std::numeric_limits<std::uint32_t>::max() || target.sections.empty()) {
        return PatchTransactionReport{
            .status = PatchTransactionStatus::rejected_plan,
            .byte_state = PatchByteState::unknown,
        };
    }

    const auto image_size_u32 = static_cast<std::uint32_t>(target.image_size);
    std::array<BytePatchTarget, required_gate_count> targets{};
    std::array<ByteWindowView, required_gate_count> windows{};
    for (std::size_t index = 0U; index < required_gate_count; ++index) {
        const auto& signature = keyboard_gate_signatures[index];
        const auto window_size = signature.expected_window.size();
        if (plan.patch_rvas[index] != signature.patch_rva() || window_size == 0U ||
            signature.patch_offset >= window_size ||
            !inputnext::adapters::native::section_contains_rva(target.sections,
                image_size_u32,
                signature.window_rva,
                static_cast<std::uint32_t>(window_size),
                inputnext::adapters::native::PeAddressKind::code) ||
            target.image_base >
                std::numeric_limits<std::uintptr_t>::max() - signature.window_rva - window_size) {
            return PatchTransactionReport{
                .status = PatchTransactionStatus::rejected_plan,
                .byte_state = PatchByteState::unknown,
            };
        }

        const std::uintptr_t window_address = target.image_base + signature.window_rva;
        targets[index] = BytePatchTarget{
            .address = target.image_base + signature.patch_rva(),
            .expected_original = std::byte{original_ja_opcode},
            .patched_value = std::byte{patched_jne_opcode},
        };
        windows[index] = ByteWindowView{
            .base_address = window_address,
            .expected_bytes = signature.expected_window,
            .patch_offset = signature.patch_offset,
        };
    }

    const PatchTransactionMode mode = (plan.status == ControlMapPlanStatus::already_patched)
                                          ? PatchTransactionMode::verify_already_patched
                                          : PatchTransactionMode::apply_patch;
    return apply_byte_patch_transaction(targets,
        windows,
        ExecutableCodeRange{.base_address = target.image_base, .size = target.image_size},
        backend,
        mode);
}

} // namespace fallout4_adapter::native
