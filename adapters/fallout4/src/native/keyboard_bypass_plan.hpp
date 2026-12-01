#pragma once

#include "common/native/byte_patch.hpp"
#include "common/native/byte_patch_transaction.hpp"
#include "common/native/pe_image.hpp"
#include "native/runtime_profile.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace fallout4_adapter::native {

inline constexpr std::size_t max_gate_count = 2U;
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
    std::size_t gate_count{};
    std::array<std::uintptr_t, max_gate_count> patch_rvas{};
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

// Verified Fallout4.exe 1.10.163.0 `ControlMap` site (RVA 0x1B29B20..+20, patch RVA 0x1B29B2C):
//   80 BB 41 01 00 00 00      cmp byte ptr [rbx+141h], 0
//   74 1B                     je  +1Bh
//   83 FF 01                  cmp edi, 1
//   77 16                     ja  +16h   ; byte [12] -> 0x75 (jne)
//   83 FA FF                  cmp edx, -1
//   0F 94 C0                  sete al
inline constexpr std::array<std::uint8_t, 20> og_gate_1_window{
    0x80U,
    0xBBU,
    0x41U,
    0x01U,
    0x00U,
    0x00U,
    0x00U,
    0x74U,
    0x1BU,
    0x83U,
    0xFFU,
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

inline constexpr std::array<ControlMapGateSignature, max_gate_count> ae_keyboard_gate_signatures{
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

inline constexpr std::array<ControlMapGateSignature, 1U> og_keyboard_gate_signatures{
    ControlMapGateSignature{
        .window_rva = 0x1B29B20U,
        .patch_offset = 12U,
        .expected_window = detail::og_gate_1_window,
    },
};

[[nodiscard]] constexpr std::span<const ControlMapGateSignature> control_map_gate_signatures(
    GameRuntime runtime) noexcept {
    switch (runtime) {
    case GameRuntime::og_1_10_163:
        return og_keyboard_gate_signatures;
    case GameRuntime::ae_1_11_240:
        return ae_keyboard_gate_signatures;
    }
    return {};
}

namespace detail {

template <std::size_t Count, inputnext::adapters::native::BytePatchBackend Backend>
[[nodiscard]] inputnext::adapters::native::PatchTransactionReport apply_fixed_gate_transaction(
    std::span<const inputnext::adapters::native::BytePatchTarget> targets,
    std::span<const inputnext::adapters::native::ByteWindowView> windows,
    inputnext::adapters::native::ExecutableCodeRange range,
    Backend& backend,
    inputnext::adapters::native::PatchTransactionMode mode) noexcept {
    std::array<inputnext::adapters::native::BytePatchTarget, Count> exact_targets{};
    for (std::size_t index = 0U; index < Count; ++index) {
        exact_targets[index] = targets[index];
    }
    return inputnext::adapters::native::apply_byte_patch_transaction(exact_targets,
        windows.first(Count),
        range,
        backend,
        mode);
}

} // namespace detail

/// Plans ControlMap keyboard-bypass patches from verified runtime gate signatures.
[[nodiscard]] inline ControlMapBypassPlan plan_control_map_keyboard_bypass(
    std::span<const std::byte> image,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    std::span<const ControlMapGateSignature> gate_signatures) noexcept {
    ControlMapBypassPlan plan{};
    if (image.empty() || sections.empty() || gate_signatures.empty() ||
        gate_signatures.size() > max_gate_count ||
        image.size() > std::numeric_limits<std::uint32_t>::max()) {
        return plan;
    }

    plan.gate_count = gate_signatures.size();
    std::size_t original_count{};
    std::size_t patched_count{};
    for (std::size_t index = 0U; index < gate_signatures.size(); ++index) {
        const auto& signature = gate_signatures[index];
        plan.patch_rvas[index] = signature.patch_rva();
        const auto state = detail::inspect_site_window(image, sections, signature);
        if (state == detail::SiteMatchState::mismatch) {
            plan.status = ControlMapPlanStatus::signature_mismatch;
            return plan;
        }
        if (state == detail::SiteMatchState::original_ja) {
            ++original_count;
        } else {
            ++patched_count;
        }
    }

    if (original_count == gate_signatures.size()) {
        plan.status = ControlMapPlanStatus::ready_to_patch;
    } else if (patched_count == gate_signatures.size()) {
        plan.status = ControlMapPlanStatus::already_patched;
    } else {
        plan.status = ControlMapPlanStatus::unexpected_site_state;
    }
    return plan;
}

[[nodiscard]] inline ControlMapBypassPlan plan_control_map_keyboard_bypass(
    std::span<const std::byte> image,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    GameRuntime runtime) noexcept {
    return plan_control_map_keyboard_bypass(image, sections, control_map_gate_signatures(runtime));
}

/// Install during plugin load while the target code and page protections are stable and no
/// thread executes the patch sites. See apply_byte_patch_transaction for the full preconditions.
template <inputnext::adapters::native::BytePatchBackend Backend>
[[nodiscard]] inputnext::adapters::native::PatchTransactionReport apply_control_map_keyboard_bypass(
    const ControlMapBypassPlan& plan,
    const ControlMapPatchTarget& target,
    Backend& backend,
    std::span<const ControlMapGateSignature> gate_signatures) noexcept {
    using inputnext::adapters::native::BytePatchTarget;
    using inputnext::adapters::native::ByteWindowView;
    using inputnext::adapters::native::ExecutableCodeRange;
    using inputnext::adapters::native::PatchByteState;
    using inputnext::adapters::native::PatchTransactionMode;
    using inputnext::adapters::native::PatchTransactionReport;
    using inputnext::adapters::native::PatchTransactionStatus;

    const bool applicable = plan.status == ControlMapPlanStatus::ready_to_patch ||
                            plan.status == ControlMapPlanStatus::already_patched;
    if (!applicable || gate_signatures.empty() || gate_signatures.size() > max_gate_count ||
        plan.gate_count != gate_signatures.size() || target.image_base == 0U ||
        target.image_size == 0U || target.image_size > std::numeric_limits<std::uint32_t>::max() ||
        target.sections.empty()) {
        return PatchTransactionReport{
            .status = PatchTransactionStatus::rejected_plan,
            .byte_state = PatchByteState::unknown,
        };
    }

    const auto image_size_u32 = static_cast<std::uint32_t>(target.image_size);
    std::array<BytePatchTarget, max_gate_count> targets{};
    std::array<ByteWindowView, max_gate_count> windows{};
    for (std::size_t index = 0U; index < gate_signatures.size(); ++index) {
        const auto& signature = gate_signatures[index];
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
    const ExecutableCodeRange range{.base_address = target.image_base, .size = target.image_size};
    if (gate_signatures.size() == 1U) {
        return detail::apply_fixed_gate_transaction<1U>(targets, windows, range, backend, mode);
    }
    return detail::apply_fixed_gate_transaction<2U>(targets, windows, range, backend, mode);
}

template <inputnext::adapters::native::BytePatchBackend Backend>
[[nodiscard]] inputnext::adapters::native::PatchTransactionReport apply_control_map_keyboard_bypass(
    const ControlMapBypassPlan& plan,
    const ControlMapPatchTarget& target,
    Backend& backend,
    GameRuntime runtime) noexcept {
    return apply_control_map_keyboard_bypass(plan,
        target,
        backend,
        control_map_gate_signatures(runtime));
}

} // namespace fallout4_adapter::native
