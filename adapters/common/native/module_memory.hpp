#pragma once

#include "common/native/pe_image.hpp"

#include <Windows.h>
#ifdef ERROR
#    undef ERROR
#endif

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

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

[[nodiscard]] constexpr MemoryAccess memory_access_for_pe_kind(PeAddressKind kind) noexcept {
    switch (kind) {
    case PeAddressKind::code:
        return MemoryAccess::readable_executable;
    case PeAddressKind::data:
        return MemoryAccess::readable;
    case PeAddressKind::writable_data:
        return MemoryAccess::readable_writable;
    }
    return MemoryAccess::readable;
}

[[nodiscard]] inline bool accessible_pe_rva(std::span<const std::byte> image_bytes,
    PeRvaExtent extent,
    PeAddressKind kind) noexcept {
    const auto base = reinterpret_cast<std::uintptr_t>(image_bytes.data());
    return !image_bytes.empty() && extent.size != 0U && extent.rva <= image_bytes.size() &&
           extent.size <= image_bytes.size() - extent.rva && base <= UINTPTR_MAX - extent.rva &&
           accessible_module_range(image_bytes.data(),
               base + extent.rva,
               extent.size,
               memory_access_for_pe_kind(kind));
}

[[nodiscard]] inline bool
pe_span_memory_accessible(const void* context, PeRvaExtent extent, PeAddressKind kind) noexcept {
    const auto* image = static_cast<const std::span<const std::byte>*>(context);
    return image != nullptr && accessible_pe_rva(*image, extent, kind);
}

} // namespace inputnext::adapters::native
