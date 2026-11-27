#pragma once

#include <Windows.h>
#ifdef ERROR
#    undef ERROR
#endif

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace inputnext::adapters::native {

enum class MemoryAccess : std::uint8_t {
    readable,
    readable_executable,
    readable_writable,
};

namespace detail {

[[nodiscard]] inline bool protection_matches(DWORD protect, MemoryAccess access) noexcept {
    constexpr DWORD forbidden_flags = PAGE_NOACCESS | PAGE_GUARD;
    if ((protect & forbidden_flags) != 0U) {
        return false;
    }

    const DWORD base_protect = protect & 0xFFU;
    switch (access) {
    case MemoryAccess::readable:
        return base_protect == PAGE_READONLY || base_protect == PAGE_READWRITE ||
               base_protect == PAGE_WRITECOPY || base_protect == PAGE_EXECUTE_READ ||
               base_protect == PAGE_EXECUTE_READWRITE || base_protect == PAGE_EXECUTE_WRITECOPY;
    case MemoryAccess::readable_executable:
        return base_protect == PAGE_EXECUTE_READ || base_protect == PAGE_EXECUTE_READWRITE ||
               base_protect == PAGE_EXECUTE_WRITECOPY;
    case MemoryAccess::readable_writable:
        return base_protect == PAGE_READWRITE || base_protect == PAGE_WRITECOPY ||
               base_protect == PAGE_EXECUTE_READWRITE || base_protect == PAGE_EXECUTE_WRITECOPY;
    }
    return false;
}

} // namespace detail

/// Verifies via VirtualQuery that [range_begin, range_begin + range_size) is committed,
/// belongs to `module_base`, has no guard/noaccess flags, and permits requested access.
[[nodiscard]] inline bool accessible_module_range(const void* module_base,
    std::uintptr_t range_begin,
    std::size_t range_size,
    MemoryAccess access) noexcept {
    if (!module_base || range_begin == 0U || range_size == 0U ||
        range_begin > std::numeric_limits<std::uintptr_t>::max() - range_size) {
        return false;
    }

    std::uintptr_t cursor = range_begin;
    std::size_t remaining = range_size;
    while (remaining > 0U) {
        MEMORY_BASIC_INFORMATION mbi{};
        // NOLINTNEXTLINE(performance-no-int-to-ptr) - VirtualQuery requires a pointer.
        const auto* query_address = reinterpret_cast<const void*>(cursor);
        if (VirtualQuery(query_address, &mbi, sizeof(mbi)) != sizeof(mbi) ||
            mbi.State != MEM_COMMIT || mbi.AllocationBase != module_base ||
            !detail::protection_matches(mbi.Protect, access)) {
            return false;
        }

        const auto region_begin = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress);
        if (cursor < region_begin) {
            return false;
        }
        const std::size_t region_offset = cursor - region_begin;
        if (mbi.RegionSize <= region_offset) {
            return false;
        }

        const std::size_t covered = std::min<std::size_t>(remaining,
            static_cast<std::size_t>(mbi.RegionSize - region_offset));
        cursor += covered;
        remaining -= covered;
    }
    return true;
}

} // namespace inputnext::adapters::native
