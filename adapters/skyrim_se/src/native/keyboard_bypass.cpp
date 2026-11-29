#include "native/keyboard_bypass.hpp"
#include "native/keyboard_bypass_plan.hpp"
#include "native/runtime_version.hpp"

#include <REL/Module.h>
#include <SKSE/Logger.h>

#include "common/native/byte_patch.hpp"
#include "common/native/module_memory.hpp"
#include "common/native/windows_byte_patch.hpp"

#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>

namespace skyrim_adapter::native {
namespace {

using inputnext::adapters::native::PatchTransactionReport;
using inputnext::adapters::native::PatchTransactionStatus;

template <class Log>
void log_safely(Log&& log, const char* fallback) noexcept {
    try {
        std::forward<Log>(log)();
    } catch (...) {
        OutputDebugStringA(fallback);
    }
}

void log_patch_result(const ControlMapBypassPlan& plan,
    const PatchTransactionReport& report) noexcept {
    switch (report.status) {
    case PatchTransactionStatus::applied:
        log_safely(
            [&plan] {
                SKSE::log::info("Keyboard bypass applied at RVAs 0x{:08X} and 0x{:08X}.",
                    plan.gates[0].patch_rva(),
                    plan.gates[1].patch_rva());
            },
            "InputNext Skyrim: keyboard bypass applied; log write failed.\n");
        break;
    case PatchTransactionStatus::already_patched:
        log_safely(
            [&plan] {
                SKSE::log::info("Keyboard bypass is already active at RVAs 0x{:08X} and 0x{:08X}.",
                    plan.gates[0].patch_rva(),
                    plan.gates[1].patch_rva());
            },
            "InputNext Skyrim: keyboard bypass is already active; log write failed.\n");
        break;
    case PatchTransactionStatus::rejected_plan:
    case PatchTransactionStatus::verification_failed:
    case PatchTransactionStatus::write_failed_clean:
        log_safely(
            [&report] {
                SKSE::log::warn(
                    "Keyboard bypass skipped before modifying code (status {}, byte state {}, "
                    "apply_win32_error={}).",
                    static_cast<unsigned>(report.status),
                    static_cast<unsigned>(report.byte_state),
                    report.apply_win32_error);
            },
            "InputNext Skyrim: keyboard bypass skipped before modifying code; log write failed.\n");
        break;
    case PatchTransactionStatus::write_failed_rolled_back:
        log_safely(
            [&report] {
                SKSE::log::error("Keyboard bypass write failed and was rolled back "
                                 "(apply_win32_error={}, rollback_win32_error={}).",
                    report.apply_win32_error,
                    report.rollback_win32_error);
            },
            "InputNext Skyrim: keyboard bypass write failed and was rolled back; log write "
            "failed.\n");
        break;
    case PatchTransactionStatus::write_failed_partial:
        log_safely(
            [&report] {
                SKSE::log::error(
                    "Keyboard bypass rollback was incomplete (byte state {}, caches flushed {}, "
                    "protections restored {}, apply_win32_error={}, rollback_win32_error={}). "
                    "Restart Skyrim before continuing.",
                    static_cast<unsigned>(report.byte_state),
                    report.all_caches_flushed,
                    report.all_protections_restored,
                    report.apply_win32_error,
                    report.rollback_win32_error);
            },
            "InputNext Skyrim: keyboard bypass rollback incomplete; restart Skyrim before "
            "continuing.\n");
        break;
    }
}

[[nodiscard]] PatchTransactionStatus skip(PatchTransactionStatus status,
    const char* message) noexcept {
    log_safely([message] { SKSE::log::warn("{}", message); },
        "InputNext Skyrim: keyboard bypass was skipped; log write failed.\n");
    return status;
}

} // namespace

PatchTransactionStatus install_keyboard_bypass(GameVersion runtime_version) noexcept {
    using inputnext::adapters::native::accessible_module_range;
    using inputnext::adapters::native::MemoryAccess;
    using inputnext::adapters::native::ProtectedCodeByteBackend;

    if (!is_supported_runtime(runtime_version)) {
        return skip(PatchTransactionStatus::rejected_plan,
            "Keyboard bypass skipped: unsupported SKSE runtime.");
    }

    try {
        const REL::Module& module = REL::Module::get();
        const std::uintptr_t module_base = module.base();
        const REL::Segment text_segment = module.segment(REL::Segment::textx);
        const std::uintptr_t text_address = text_segment.address();
        const std::size_t text_size = text_segment.size();
        if (module_base == 0U || text_address == 0U || text_size == 0U ||
            text_address < module_base || text_size > std::numeric_limits<std::uint32_t>::max()) {
            return skip(PatchTransactionStatus::rejected_plan,
                "Keyboard bypass skipped: invalid executable .text geometry.");
        }

        const std::uintptr_t text_offset = text_address - module_base;
        if (text_offset > std::numeric_limits<std::uint32_t>::max() ||
            text_size > std::numeric_limits<std::uint32_t>::max() - text_offset ||
            text_address > std::numeric_limits<std::uintptr_t>::max() - text_size) {
            return skip(PatchTransactionStatus::rejected_plan,
                "Keyboard bypass skipped: executable .text geometry overflowed.");
        }

        const auto code_rva = static_cast<std::uint32_t>(text_offset);
        const auto* code_pointer = text_segment.pointer<const std::byte>();

        const auto* const module_pointer = module.pointer<void>();
        if (runtime_version == verified_keyboard_bypass_version) {
            const CodeRvaRange text{.rva = code_rva, .size = text_size};
            for (const auto& signature : keyboard_gate_signatures) {
                const auto width = signature.expected_window.size();
                if (!text.contains({.rva = signature.window_rva, .size = width}) ||
                    !accessible_module_range(module_pointer,
                        text_address + (signature.window_rva - code_rva),
                        width,
                        MemoryAccess::readable_executable)) {
                    return skip(PatchTransactionStatus::rejected_plan,
                        "Keyboard bypass skipped: a verified window is outside readable "
                        "executable .text.");
                }
            }
        } else if (!accessible_module_range(module_pointer,
                       text_address,
                       text_size,
                       MemoryAccess::readable_executable)) {
            return skip(PatchTransactionStatus::rejected_plan,
                "Keyboard bypass skipped: executable .text cannot be scanned safely.");
        }

        const auto code_bytes = std::span<const std::byte>{code_pointer, text_size};
        const auto plan = plan_control_map_keyboard_bypass(ControlMapCodeView{
            .code_bytes = code_bytes,
            .code_rva = code_rva,
            .version = runtime_version,
        });
        if (plan.status != ControlMapPlanStatus::ready_to_patch &&
            plan.status != ControlMapPlanStatus::already_patched) {
            log_safely(
                [&plan, runtime_version] {
                    SKSE::log::warn(
                        "Keyboard bypass skipped for Skyrim {}.{}.{}.{} (signature status {}, "
                        "matched sites {}).",
                        runtime_version.major,
                        runtime_version.minor,
                        runtime_version.patch,
                        runtime_version.build,
                        static_cast<unsigned>(plan.status),
                        plan.matched_count);
                },
                "InputNext Skyrim: keyboard bypass signature verification failed.\n");
            return PatchTransactionStatus::verification_failed;
        }

        ProtectedCodeByteBackend<required_gate_count> backend{};
        const auto report = apply_control_map_keyboard_bypass(plan,
            ControlMapPatchTarget{
                .code_base_address = text_address,
                .code_rva = code_rva,
                .code_size = text_size,
            },
            backend);
        log_patch_result(plan, report);
        return report.status;
    } catch (...) {
        OutputDebugStringA("InputNext Skyrim: unexpected keyboard bypass failure; no further patch "
                           "work attempted.\n");
        return PatchTransactionStatus::verification_failed;
    }
}

} // namespace skyrim_adapter::native
