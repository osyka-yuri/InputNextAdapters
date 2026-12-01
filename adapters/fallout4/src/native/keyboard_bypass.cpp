#include "keyboard_bypass.hpp"

#include "common/native/byte_patch.hpp"
#include "common/native/pe_image.hpp"
#include "native/bindings.hpp"
#include "native/keyboard_bypass_plan.hpp"
#include "native/runtime_profile.hpp"

// Include after CommonLibF4 headers because these pull <Windows.h>.
#include "common/native/module_memory.hpp"
#include "common/native/windows_byte_patch.hpp"
#include "native/diagnostic_logging.hpp"

#include <cstdint>
#include <limits>

namespace fallout4_adapter::native {
namespace {
using inputnext::adapters::native::PatchTransactionStatus;

void log_bypass_sites_info(const char* state_label, const ControlMapBypassPlan& plan) noexcept {
    if (plan.gate_count == 1U) {
        log_info("Fallout 4 keyboard-with-gamepad bypass {} at RVA 0x{:X}.",
            state_label,
            plan.patch_rvas[0]);
        return;
    }
    log_info("Fallout 4 keyboard-with-gamepad bypass {} at RVAs 0x{:X}, 0x{:X}.",
        state_label,
        plan.patch_rvas[0],
        plan.patch_rvas[1]);
}

void log_bypass_mismatch_warn(const ControlMapBypassPlan& plan) noexcept {
    if (plan.gate_count == 1U) {
        log_warn("Fallout 4 keyboard-with-gamepad bypass skipped: signature status {} at RVA "
                 "0x{:X}; 0 bytes written.",
            static_cast<unsigned>(plan.status),
            plan.patch_rvas[0]);
        return;
    }
    log_warn("Fallout 4 keyboard-with-gamepad bypass skipped: signature status {} at RVAs "
             "0x{:X}, 0x{:X}; 0 bytes written.",
        static_cast<unsigned>(plan.status),
        plan.patch_rvas[0],
        plan.patch_rvas[1]);
}

void log_patch_result(const ControlMapBypassPlan& plan,
    const inputnext::adapters::native::PatchTransactionReport& report) noexcept {
    switch (report.status) {
    case PatchTransactionStatus::applied:
    case PatchTransactionStatus::already_patched:
        log_bypass_sites_info(report.status == PatchTransactionStatus::applied ? "active"
                                                                               : "already active",
            plan);
        break;
    case PatchTransactionStatus::rejected_plan:
    case PatchTransactionStatus::verification_failed:
    case PatchTransactionStatus::write_failed_clean:
        log_warn("Fallout 4 keyboard-with-gamepad bypass skipped before modification "
                 "(status {}, byte_state={}, apply_win32_error={}); 0 bytes changed.",
            static_cast<unsigned>(report.status),
            static_cast<unsigned>(report.byte_state),
            report.apply_win32_error);
        break;
    case PatchTransactionStatus::write_failed_rolled_back:
        log_warn("Fallout 4 keyboard-with-gamepad bypass aborted and rolled back cleanly "
                 "(original bytes, cache state, and page protections restored; "
                 "apply_win32_error={}, rollback_win32_error={}).",
            report.apply_win32_error,
            report.rollback_win32_error);
        break;
    case PatchTransactionStatus::write_failed_partial:
        log_error("Fallout 4 keyboard-with-gamepad bypass rollback incomplete "
                  "(byte_state={}, caches_flushed={}, protections_restored={}, "
                  "apply_win32_error={}, rollback_win32_error={}).",
            static_cast<unsigned>(report.byte_state),
            report.all_caches_flushed,
            report.all_protections_restored,
            report.apply_win32_error,
            report.rollback_win32_error);
        break;
    }
}

} // namespace

PatchTransactionStatus install_keyboard_bypass() noexcept {
    using inputnext::adapters::native::accessible_module_range;
    using inputnext::adapters::native::MemoryAccess;
    using inputnext::adapters::native::PeAddressKind;
    using inputnext::adapters::native::ProtectedCodeByteBackend;
    using inputnext::adapters::native::section_contains_rva;

    const auto runtime = active_game_runtime();
    if (!runtime) {
        log_warn("Fallout 4 keyboard-with-gamepad bypass skipped: verified runtime unavailable.");
        return PatchTransactionStatus::rejected_plan;
    }

    const auto gate_signatures = control_map_gate_signatures(*runtime);
    const auto image = checked_image_bytes();
    const auto image_base = checked_image_base();
    const auto sections = checked_image_sections();
    if (gate_signatures.empty() || image.empty() || image_base == 0U || sections.empty() ||
        image.size() > std::numeric_limits<std::uint32_t>::max() ||
        image_base > std::numeric_limits<std::uintptr_t>::max() - image.size()) {
        log_warn("Fallout 4 keyboard-with-gamepad bypass skipped: checked image unavailable.");
        return PatchTransactionStatus::rejected_plan;
    }

    const auto image_size = static_cast<std::uint32_t>(image.size());
    for (const auto& signature : gate_signatures) {
        const auto width = static_cast<std::uint32_t>(signature.expected_window.size());
        if (!section_contains_rva(sections,
                image_size,
                signature.window_rva,
                width,
                PeAddressKind::code) ||
            !accessible_module_range(image.data(),
                image_base + signature.window_rva,
                width,
                MemoryAccess::readable_executable)) {
            log_warn("Fallout 4 keyboard-with-gamepad bypass skipped: code window at RVA "
                     "0x{:X} is unreadable or non-executable.",
                signature.window_rva);
            return PatchTransactionStatus::rejected_plan;
        }
    }

    const auto plan = plan_control_map_keyboard_bypass(image, sections, gate_signatures);
    if (plan.status != ControlMapPlanStatus::ready_to_patch &&
        plan.status != ControlMapPlanStatus::already_patched) {
        log_bypass_mismatch_warn(plan);
        return PatchTransactionStatus::verification_failed;
    }

    ProtectedCodeByteBackend<max_gate_count> backend{};
    const auto report = apply_control_map_keyboard_bypass(plan,
        ControlMapPatchTarget{.image_base = image_base,
            .image_size = image_size,
            .sections = sections},
        backend,
        gate_signatures);
    log_patch_result(plan, report);
    return report.status;
}

} // namespace fallout4_adapter::native
