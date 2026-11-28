#pragma once

#include "common/native/byte_patch.hpp"

#include <Windows.h>
#ifdef ERROR
#    undef ERROR
#endif

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace inputnext::adapters::native {

/// Single-transaction Windows virtual-memory byte patch backend.
/// Lifecycle & invariants:
/// - Callers must validate committed, readable executable pages before reading or writing.
/// - Each `site_index` caches the original OS page protection on first `write_byte` and remains
///   bound to that address; do not reuse across distinct address sets or external `VirtualProtect`
///   changes.
/// - Writing multiple targets requires a distinct OS virtual memory page per target
///   (`SYSTEM_INFO::dwPageSize`), enforced by `can_write_targets` before the first write.
template <std::size_t Capacity>
class ProtectedCodeByteBackend final {
public:
    [[nodiscard]] bool can_write_targets(std::span<const BytePatchTarget> targets) const noexcept {
        if (targets.size() > Capacity) {
            return false;
        }
        if (targets.size() < 2U) {
            return true;
        }
        SYSTEM_INFO system_info{};
        GetSystemInfo(&system_info);
        const auto page_size = static_cast<std::uintptr_t>(system_info.dwPageSize);
        if (page_size == 0U) {
            return false;
        }
        for (std::size_t index = 0U; index < targets.size(); ++index) {
            const auto page_index = targets[index].address / page_size;
            for (std::size_t other = index + 1U; other < targets.size(); ++other) {
                if (targets[other].address / page_size == page_index) {
                    return false;
                }
            }
        }
        return true;
    }

    /// Precondition: `address` must point to committed, readable code memory.
    /// `noexcept` does not trap OS access violations.
    [[nodiscard]] std::optional<std::byte> read_byte(std::uintptr_t address) const noexcept {
        if (address == 0U) {
            return std::nullopt;
        }
        // NOLINTNEXTLINE(performance-no-int-to-ptr) - Validated executable code address.
        const auto* source = reinterpret_cast<const std::byte*>(address);
        return *source;
    }

    [[nodiscard]] BytePatchResult write_byte(BytePatchRequest request) noexcept {
        if (request.address == 0U || request.site_index >= Capacity) {
            return BytePatchResult{
                .written = false,
                .cache_flushed = false,
                .protection_restored = true,
            };
        }

        // NOLINTNEXTLINE(performance-no-int-to-ptr) - Validated executable code address.
        auto* target = reinterpret_cast<std::byte*>(request.address);
        DWORD observed_protection{};
        // Preserve the existing CFG call targets in both executable protection transitions.
        constexpr DWORD writable_protection = PAGE_EXECUTE_READWRITE | PAGE_TARGETS_NO_UPDATE;
        if (VirtualProtect(target, 1U, writable_protection, &observed_protection) == FALSE) {
            return BytePatchResult{
                .written = false,
                .cache_flushed = false,
                .protection_restored = !protection_degraded_[request.site_index],
                .win32_error = static_cast<std::uint32_t>(GetLastError()),
            };
        }

        if (!has_saved_protection_[request.site_index]) {
            saved_protections_[request.site_index] = observed_protection;
            has_saved_protection_[request.site_index] = true;
        }

        *target = request.value;
        const bool flushed = FlushInstructionCache(GetCurrentProcess(), target, 1U) != FALSE;
        const auto flush_error = flushed ? 0U : static_cast<std::uint32_t>(GetLastError());

        DWORD ignored_protection{};
        const bool restored = VirtualProtect(target,
                                  1U,
                                  saved_protections_[request.site_index] | PAGE_TARGETS_NO_UPDATE,
                                  &ignored_protection) != FALSE;
        const auto restore_error = restored ? 0U : static_cast<std::uint32_t>(GetLastError());
        protection_degraded_[request.site_index] = !restored;

        return BytePatchResult{
            .written = true,
            .cache_flushed = flushed,
            .protection_restored = restored,
            .win32_error = (flush_error != 0U) ? flush_error : restore_error,
        };
    }

private:
    std::array<DWORD, Capacity> saved_protections_{};
    std::array<bool, Capacity> has_saved_protection_{};
    std::array<bool, Capacity> protection_degraded_{};
};

} // namespace inputnext::adapters::native
