#pragma once

#include "common/native/byte_patch.hpp"
#include "common/native/byte_patch_transaction.hpp"
#include "common/native/pe_image.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace skyrim_adapter::native {

namespace pe_detail = inputnext::adapters::native::pe_detail;

using inputnext::adapters::native::image_section_discardable;
using inputnext::adapters::native::image_section_execute;
using inputnext::adapters::native::image_section_read;
using inputnext::adapters::native::image_section_write;
using inputnext::adapters::native::ImageSectionRange;
using inputnext::adapters::native::parse_pe32_sections;
using inputnext::adapters::native::pe_header_probe_size;
using inputnext::adapters::native::pe_max_sections;
using inputnext::adapters::native::pe_parse_status_name;
using inputnext::adapters::native::PeAddressKind;
using inputnext::adapters::native::PeImageSummary;
using inputnext::adapters::native::PeParseStatus;
using inputnext::adapters::native::section_contains_rva;

inline constexpr std::size_t required_gate_count = 1U;
inline constexpr std::uint8_t original_jne_opcode = 0x75U;
inline constexpr std::uint8_t patched_jmp_opcode = 0xEBU;

// Matches SKSE `RUNTIME_VERSION_1_9_32_0` (`MAKE_SKYRIM_VERSION(9, 32, 0)`).
inline constexpr std::uint32_t supported_runtime_version = 0x09200000U;

/// Returns true only for Skyrim LE 1.9.32.0.
[[nodiscard]] constexpr bool is_supported_runtime_version(std::uint32_t runtime_version) noexcept {
    return runtime_version == supported_runtime_version;
}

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
};

struct ControlMapBypassPlan {
    ControlMapPlanStatus status{ControlMapPlanStatus::invalid_image};
    std::uintptr_t patch_rva{};
};

struct ControlMapPatchTarget {
    std::uintptr_t image_base{};
    std::size_t image_size{};
    std::span<const ImageSectionRange> sections;
};

namespace detail {

// Verified TESV.exe 1.9.32.0 `InputManager::ReceiveEvent` keyboard lockout gate
// (`0x00A6716E..0x00A671C3` at image base `0x00400000`, 0 base relocations inside the window;
// the next instruction at RVA `0x006671C3` contains a relocation at `0x006671C4`):
//   +0x00: 8B 4C 24 18             mov  ecx, dword ptr [esp+18h]      ; InputManager*
//   +0x04: 80 B9 9A 00 00 00 00    cmp  byte ptr [ecx+9Ah], 0         ; ignoreActivateDisabledEvents
//   +0x0B: 74 07                   je   +07h                          ; -> +0x14
//   +0x0D: F6 44 24 3C 04          test byte ptr [esp+3Ch], 4
//   +0x12: 75 41                   jne  +41h                          ; -> +0x55
//   +0x14: 80 B9 99 00 00 00 00    cmp  byte ptr [ecx+99h], 0         ; ignoreKeyboardMouse
//   +0x1B: 74 1A                   je   +1Ah                          ; -> +0x37
//   +0x1D: 83 F8 01                cmp  eax, 1                        ; kDeviceType_Mouse
//   +0x20: 74 04                   je   +04h                          ; -> +0x26 (preserve mouse lockout)
//   +0x22: 85 C0                   test eax, eax                      ; kDeviceType_Keyboard
//   +0x24: 75 11                   jne  +11h                          ; -> +0x37; PATCH 0x75 -> 0xEB (jmp +11h)
//   +0x26: 83 FE FF                cmp  esi, -1
//   +0x29: 0F 94 C0                sete al
//   +0x2C: 84 C0                   test al, al
//   +0x2E: 74 25                   je   +25h                          ; -> +0x55
//   +0x30: 8D 44 24 30             lea  eax, [esp+30h]
//   +0x34: 50                      push eax
//   +0x35: EB 23                   jmp  +23h
//   +0x37: 80 B9 98 00 00 00 00    cmp  byte ptr [ecx+98h], 0         ; allowTextInput
//   +0x3E: 76 04                   jbe  +04h                          ; -> +0x44
//   +0x40: 85 C0                   test eax, eax
//   +0x42: 74 11                   je   +11h                          ; -> +0x55
//   +0x44: 83 FE FF                cmp  esi, -1
//   +0x47: 74 E7                   je   +E7h                          ; -> +0x30
//   +0x49: 8B 91 90 00 00 00       mov  edx, dword ptr [ecx+90h]      ; enabledControls
//   +0x4F: 23 D6                   and  edx, esi
//   +0x51: 3B D6                   cmp  edx, esi
//   +0x53: 74 DB                   je   +DBh                          ; -> +0x30
inline constexpr std::array<std::uint8_t, 85> gate_window{
    0x8BU,
    0x4CU,
    0x24U,
    0x18U,
    0x80U,
    0xB9U,
    0x9AU,
    0x00U,
    0x00U,
    0x00U,
    0x00U,
    0x74U,
    0x07U,
    0xF6U,
    0x44U,
    0x24U,
    0x3CU,
    0x04U,
    0x75U,
    0x41U,
    0x80U,
    0xB9U,
    0x99U,
    0x00U,
    0x00U,
    0x00U,
    0x00U,
    0x74U,
    0x1AU,
    0x83U,
    0xF8U,
    0x01U,
    0x74U,
    0x04U,
    0x85U,
    0xC0U,
    0x75U,
    0x11U,
    0x83U,
    0xFEU,
    0xFFU,
    0x0FU,
    0x94U,
    0xC0U,
    0x84U,
    0xC0U,
    0x74U,
    0x25U,
    0x8DU,
    0x44U,
    0x24U,
    0x30U,
    0x50U,
    0xEBU,
    0x23U,
    0x80U,
    0xB9U,
    0x98U,
    0x00U,
    0x00U,
    0x00U,
    0x00U,
    0x76U,
    0x04U,
    0x85U,
    0xC0U,
    0x74U,
    0x11U,
    0x83U,
    0xFEU,
    0xFFU,
    0x74U,
    0xE7U,
    0x8BU,
    0x91U,
    0x90U,
    0x00U,
    0x00U,
    0x00U,
    0x23U,
    0xD6U,
    0x3BU,
    0xD6U,
    0x74U,
    0xDBU,
};

enum class SiteMatchState : std::uint8_t { mismatch, original_jne, patched_jmp };

[[nodiscard]] inline SiteMatchState inspect_site_window(std::span<const std::byte> image,
    std::span<const ImageSectionRange> sections,
    const ControlMapGateSignature& site) noexcept {
    if (site.expected_window.empty() || site.patch_offset >= site.expected_window.size() ||
        image.size() > std::numeric_limits<std::uint32_t>::max()) {
        return SiteMatchState::mismatch;
    }
    const auto image_size_u32 = static_cast<std::uint32_t>(image.size());
    if (!section_contains_rva(sections,
            image_size_u32,
            site.window_rva,
            static_cast<std::uint32_t>(site.expected_window.size()),
            PeAddressKind::code)) {
        return SiteMatchState::mismatch;
    }

    const auto window_begin = static_cast<std::size_t>(site.window_rva);
    std::uint8_t observed_gate{};
    for (std::size_t index = 0U; index < site.expected_window.size(); ++index) {
        const auto actual = std::to_integer<std::uint8_t>(image[window_begin + index]);
        if (index == site.patch_offset) {
            if (actual != original_jne_opcode && actual != patched_jmp_opcode) {
                return SiteMatchState::mismatch;
            }
            observed_gate = actual;
            continue;
        }
        if (actual != site.expected_window[index]) {
            return SiteMatchState::mismatch;
        }
    }
    return observed_gate == patched_jmp_opcode ? SiteMatchState::patched_jmp
                                               : SiteMatchState::original_jne;
}

} // namespace detail

inline constexpr ControlMapGateSignature control_map_gate_signature{
    .window_rva = 0x0066716EU,
    .patch_offset = 0x24U,
    .expected_window = detail::gate_window,
};

static_assert(!control_map_gate_signature.expected_window.empty(),
    "Gate signature window must not be empty.");
static_assert(control_map_gate_signature.patch_offset <
                  control_map_gate_signature.expected_window.size(),
    "Gate patch offset must fall within signature window.");

/// Rejects invalid images, writable/out-of-section code windows, and mismatched signatures.
[[nodiscard]] inline ControlMapBypassPlan plan_control_map_keyboard_bypass(
    std::span<const std::byte> image,
    std::span<const ImageSectionRange> sections) noexcept {
    ControlMapBypassPlan plan{};
    if (image.empty() || sections.empty() ||
        image.size() > std::numeric_limits<std::uint32_t>::max()) {
        return plan;
    }

    plan.patch_rva = control_map_gate_signature.patch_rva();
    switch (detail::inspect_site_window(image, sections, control_map_gate_signature)) {
    case detail::SiteMatchState::mismatch:
        plan.status = ControlMapPlanStatus::signature_mismatch;
        break;
    case detail::SiteMatchState::original_jne:
        plan.status = ControlMapPlanStatus::ready_to_patch;
        break;
    case detail::SiteMatchState::patched_jmp:
        plan.status = ControlMapPlanStatus::already_patched;
        break;
    }
    return plan;
}

/// Applies or verifies the planned byte patch during SKSEPlugin_Load under the preconditions
/// of apply_byte_patch_transaction.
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
    constexpr auto window_size = control_map_gate_signature.expected_window.size();
    if (!applicable || target.image_base == 0U || target.image_size == 0U ||
        target.image_size > std::numeric_limits<std::uint32_t>::max() || target.sections.empty() ||
        plan.patch_rva != control_map_gate_signature.patch_rva() ||
        !section_contains_rva(target.sections,
            static_cast<std::uint32_t>(target.image_size),
            control_map_gate_signature.window_rva,
            static_cast<std::uint32_t>(window_size),
            PeAddressKind::code) ||
        target.image_base > std::numeric_limits<std::uintptr_t>::max() -
                                control_map_gate_signature.window_rva - window_size) {
        return PatchTransactionReport{
            .status = PatchTransactionStatus::rejected_plan,
            .byte_state = PatchByteState::unknown,
        };
    }

    const std::array<BytePatchTarget, required_gate_count> targets{
        BytePatchTarget{
            .address = target.image_base + control_map_gate_signature.patch_rva(),
            .expected_original = std::byte{original_jne_opcode},
            .patched_value = std::byte{patched_jmp_opcode},
        },
    };
    const std::array<ByteWindowView, required_gate_count> windows{
        ByteWindowView{
            .base_address = target.image_base + control_map_gate_signature.window_rva,
            .expected_bytes = control_map_gate_signature.expected_window,
            .patch_offset = control_map_gate_signature.patch_offset,
        },
    };
    const PatchTransactionMode mode = (plan.status == ControlMapPlanStatus::already_patched)
                                          ? PatchTransactionMode::verify_already_patched
                                          : PatchTransactionMode::apply_patch;
    return apply_byte_patch_transaction(targets,
        windows,
        ExecutableCodeRange{.base_address = target.image_base, .size = target.image_size},
        backend,
        mode);
}

} // namespace skyrim_adapter::native
