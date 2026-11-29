#include "keyboard_bypass.hpp"

#include "common/native/byte_patch.hpp"
#include "common/native/windows_byte_patch.hpp"
#include "native/diagnostics.hpp"
#include "native/keyboard_bypass_plan.hpp"

#include <Windows.h>

#include "common/native/module_memory.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace skyrim_adapter::native {
namespace {
using inputnext::adapters::native::PatchTransactionStatus;

void log_patch_result(const ControlMapBypassPlan& plan,
    const inputnext::adapters::native::PatchTransactionReport& report) noexcept {
    const auto patch_rva_u32 = static_cast<std::uint32_t>(plan.patch_rva);
    switch (report.status) {
    case PatchTransactionStatus::applied:
        diagnostics::write("keyboard_bypass=active rva=0x",
            diagnostics::detail::Hex32{patch_rva_u32});
        break;
    case PatchTransactionStatus::already_patched:
        diagnostics::write("keyboard_bypass=already_active rva=0x",
            diagnostics::detail::Hex32{patch_rva_u32});
        break;
    case PatchTransactionStatus::rejected_plan:
    case PatchTransactionStatus::verification_failed:
    case PatchTransactionStatus::write_failed_clean:
        diagnostics::write("keyboard_bypass=skipped_before_modify status=",
            static_cast<unsigned>(report.status),
            " byte_state=",
            static_cast<unsigned>(report.byte_state),
            " apply_win32_error=",
            report.apply_win32_error);
        break;
    case PatchTransactionStatus::write_failed_rolled_back:
        diagnostics::write("keyboard_bypass=rolled_back apply_win32_error=",
            report.apply_win32_error,
            " rollback_win32_error=",
            report.rollback_win32_error);
        break;
    case PatchTransactionStatus::write_failed_partial:
        diagnostics::write("keyboard_bypass=rollback_incomplete byte_state=",
            static_cast<unsigned>(report.byte_state),
            " caches_flushed=",
            report.all_caches_flushed ? 1U : 0U,
            " protections_restored=",
            report.all_protections_restored ? 1U : 0U,
            " apply_win32_error=",
            report.apply_win32_error,
            " rollback_win32_error=",
            report.rollback_win32_error);
        break;
    }
}

} // namespace

PatchTransactionStatus install_keyboard_bypass(std::uint32_t runtime_version) noexcept {
    using inputnext::adapters::native::accessible_module_range;
    using inputnext::adapters::native::MemoryAccess;
    using inputnext::adapters::native::ProtectedCodeByteBackend;

    if (!is_supported_runtime_version(runtime_version)) {
        diagnostics::write("keyboard_bypass=skipped reason=unsupported_runtime packed=0x",
            diagnostics::detail::Hex32{runtime_version});
        return PatchTransactionStatus::rejected_plan;
    }

    HMODULE const host_module = GetModuleHandleW(nullptr);
    if (!host_module) {
        diagnostics::write("keyboard_bypass=skipped reason=missing_host_module");
        return PatchTransactionStatus::rejected_plan;
    }

    const auto image_base = reinterpret_cast<std::uintptr_t>(host_module);
    if (!accessible_module_range(host_module,
            image_base,
            pe_header_probe_size,
            MemoryAccess::readable)) {
        diagnostics::write("keyboard_bypass=skipped reason=unreadable_pe_headers");
        return PatchTransactionStatus::rejected_plan;
    }

    const auto* const image_bytes = reinterpret_cast<const std::byte*>(host_module);
    std::array<ImageSectionRange, pe_max_sections> section_storage{};
    PeImageSummary summary{};
    const auto pe_status =
        parse_pe32_sections(std::span<const std::byte>{image_bytes, pe_header_probe_size},
            section_storage,
            summary);
    if (pe_status != PeParseStatus::ok) {
        diagnostics::write("keyboard_bypass=skipped reason=pe_validation_failed status=",
            static_cast<unsigned>(pe_status),
            " detail=",
            pe_parse_status_name(pe_status));
        return PatchTransactionStatus::rejected_plan;
    }
    if (image_base > std::numeric_limits<std::uintptr_t>::max() - summary.image_size) {
        diagnostics::write("keyboard_bypass=skipped reason=image_address_overflow");
        return PatchTransactionStatus::rejected_plan;
    }

    const std::span<const ImageSectionRange> sections{section_storage.data(),
        summary.section_count};
    constexpr auto window_size = control_map_gate_signature.expected_window.size();
    if (!section_contains_rva(sections,
            summary.image_size,
            control_map_gate_signature.window_rva,
            static_cast<std::uint32_t>(window_size),
            PeAddressKind::code) ||
        !accessible_module_range(host_module,
            image_base + control_map_gate_signature.window_rva,
            window_size,
            MemoryAccess::readable_executable)) {
        diagnostics::write("keyboard_bypass=skipped reason=unreadable_code_window rva=0x",
            diagnostics::detail::Hex32{
                static_cast<std::uint32_t>(control_map_gate_signature.window_rva)});
        return PatchTransactionStatus::rejected_plan;
    }

    const std::span<const std::byte> full_image{image_bytes, summary.image_size};
    const auto plan = plan_control_map_keyboard_bypass(full_image, sections);
    if (plan.status != ControlMapPlanStatus::ready_to_patch &&
        plan.status != ControlMapPlanStatus::already_patched) {
        diagnostics::write("keyboard_bypass=skipped reason=signature_mismatch status=",
            static_cast<unsigned>(plan.status),
            " rva=0x",
            diagnostics::detail::Hex32{static_cast<std::uint32_t>(plan.patch_rva)});
        return PatchTransactionStatus::verification_failed;
    }

    ProtectedCodeByteBackend<required_gate_count> backend{};
    const auto report = apply_control_map_keyboard_bypass(plan,
        ControlMapPatchTarget{
            .image_base = image_base,
            .image_size = summary.image_size,
            .sections = sections,
        },
        backend);
    log_patch_result(plan, report);
    return report.status;
}

} // namespace skyrim_adapter::native
