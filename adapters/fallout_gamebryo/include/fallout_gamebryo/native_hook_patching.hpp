#pragma once

#include "call_site.hpp"
#include "common/native/byte_patch.hpp"

#include <Windows.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>

namespace fallout_gamebryo {

enum class HookInstallStatus : std::uint8_t {
    installed,
    incompatible_site,
    protection_change_failed,
    signature_changed,
    instruction_cache_flush_failed,
    protection_restore_failed,
    rollback_failed,
};

[[nodiscard]] inline bool is_executable_code_region(const void* module,
    inputnext::adapters::native::ExecutableCodeRange range) noexcept {
    if (module == nullptr || range.base_address == 0U || range.size == 0U) {
        return false;
    }
    const auto* const code = std::bit_cast<const std::uint8_t*>(range.base_address);
    MEMORY_BASIC_INFORMATION region{};
    if (VirtualQuery(code, &region, sizeof(region)) != sizeof(region) ||
        region.AllocationBase != module || region.State != MEM_COMMIT || region.Type != MEM_IMAGE ||
        (region.Protect != PAGE_EXECUTE_READ && region.Protect != PAGE_EXECUTE_READWRITE &&
            region.Protect != PAGE_EXECUTE_WRITECOPY)) {
        return false;
    }
    const auto base = std::bit_cast<std::uintptr_t>(region.BaseAddress);
    if (range.base_address < base) {
        return false;
    }
    const auto offset = range.base_address - base;
    return offset <= region.RegionSize && range.size <= region.RegionSize - offset;
}

[[nodiscard]] inline bool verify_bytes(const void* module,
    std::uintptr_t address,
    std::span<const std::uint8_t> expected) noexcept {
    return is_executable_code_region(module,
               inputnext::adapters::native::ExecutableCodeRange{
                   .base_address = address,
                   .size = expected.size(),
               }) &&
           std::memcmp(std::bit_cast<const void*>(address), expected.data(), expected.size()) == 0;
}

[[nodiscard]] inline bool verify_site(const void* module, const CallSite& site) noexcept {
    return valid_call_site(site) && site.target != 0U &&
           verify_bytes(module, site.start, site.expected) &&
           matches_call_site(site, site.expected, site.target);
}

struct CallPatch {
    CallSite site;
    std::uintptr_t replacement{};
};

enum class CallPatchDirection : std::uint8_t {
    apply,
    restore,
};

// Checking the current target makes this safe for both initial installation and rollback. The full
// signature, including surrounding instructions, is checked again after making the operand writable.
[[nodiscard]] inline HookInstallStatus patch_call_operand(const CallPatch& patch,
    CallPatchDirection direction) noexcept {
    const auto& site = patch.site;
    if (!valid_call_site(site) || site.start == 0U || site.target == 0U ||
        patch.replacement == 0U ||
        site.start > std::numeric_limits<std::uintptr_t>::max() - site.expected.size()) {
        return HookInstallStatus::incompatible_site;
    }
    const auto current_target =
        direction == CallPatchDirection::apply ? site.target : patch.replacement;
    const auto next_target =
        direction == CallPatchDirection::apply ? patch.replacement : site.target;
    const auto operand_address = site.start + site.call_offset + 1U;
    const auto return_address = site.start + site.call_offset + 5U;
    const auto offset = relative_call_offset(return_address, next_target);

    auto* const operand = std::bit_cast<std::uint8_t*>(operand_address);
    DWORD old_protection{};
    // Preserve the existing CFG call targets in both executable protection transitions.
    constexpr DWORD writable_protection = PAGE_EXECUTE_READWRITE | PAGE_TARGETS_NO_UPDATE;
    if (!VirtualProtect(operand, sizeof(offset), writable_protection, &old_protection)) {
        return HookInstallStatus::protection_change_failed;
    }

    const auto* const code = std::bit_cast<const std::uint8_t*>(site.start);
    const auto actual = std::span<const std::uint8_t>{code, site.expected.size()};
    if (!matches_call_site(site, actual, current_target)) {
        DWORD ignored{};
        const bool restored = VirtualProtect(operand,
                                  sizeof(offset),
                                  old_protection | PAGE_TARGETS_NO_UPDATE,
                                  &ignored) != FALSE;
        return restored ? HookInstallStatus::signature_changed
                        : HookInstallStatus::protection_restore_failed;
    }

    std::array<std::uint8_t, sizeof(offset)> original_operand{};
    std::memcpy(original_operand.data(), operand, original_operand.size());
    std::memcpy(operand, &offset, sizeof(offset));
    auto* const process = GetCurrentProcess();
    if (!FlushInstructionCache(process, operand, sizeof(offset))) {
        std::memcpy(operand, original_operand.data(), original_operand.size());
        static_cast<void>(FlushInstructionCache(process, operand, sizeof(offset)));
        DWORD ignored{};
        const bool restored = VirtualProtect(operand,
                                  sizeof(offset),
                                  old_protection | PAGE_TARGETS_NO_UPDATE,
                                  &ignored) != FALSE;
        return restored ? HookInstallStatus::instruction_cache_flush_failed
                        : HookInstallStatus::protection_restore_failed;
    }

    DWORD ignored{};
    if (!VirtualProtect(operand,
            sizeof(offset),
            old_protection | PAGE_TARGETS_NO_UPDATE,
            &ignored)) {
        std::memcpy(operand, original_operand.data(), original_operand.size());
        static_cast<void>(FlushInstructionCache(process, operand, sizeof(offset)));
        static_cast<void>(VirtualProtect(operand,
            sizeof(offset),
            old_protection | PAGE_TARGETS_NO_UPDATE,
            &ignored));
        return HookInstallStatus::protection_restore_failed;
    }
    return HookInstallStatus::installed;
}

// Each group is installed on the game thread. Check every site before changing any,
// then undo earlier writes in reverse order if the group cannot be completed.
[[nodiscard]] inline HookInstallStatus install_group(const void* module,
    std::span<const CallPatch> patches) noexcept {
    for (const auto& patch : patches) {
        if (!verify_site(module, patch.site) || patch.replacement == 0U) {
            return HookInstallStatus::incompatible_site;
        }
    }
    std::size_t patched = 0U;
    for (const auto& patch : patches) {
        const auto result = patch_call_operand(patch, CallPatchDirection::apply);
        if (result != HookInstallStatus::installed) {
            bool restored = true;
            while (patched != 0U) {
                const auto& prior = patches[--patched];
                if (patch_call_operand(prior, CallPatchDirection::restore) !=
                    HookInstallStatus::installed) {
                    restored = false;
                }
            }
            return restored ? result : HookInstallStatus::rollback_failed;
        }
        ++patched;
    }
    return HookInstallStatus::installed;
}

[[nodiscard]] inline bool pin_module(std::uintptr_t address) noexcept {
    HMODULE handle{};
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                  GET_MODULE_HANDLE_EX_FLAG_PIN,
               std::bit_cast<LPCWSTR>(address),
               &handle) != FALSE;
}

template <typename Fn>
[[nodiscard]] std::uintptr_t hook_address(Fn function) noexcept {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<std::uintptr_t>(function);
}

} // namespace fallout_gamebryo
