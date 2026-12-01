#pragma once

// Include after Catch2 headers when used in test files because this pulls <Windows.h>.

#include <Windows.h>
#ifdef ERROR
#    undef ERROR
#endif

#include <cstddef>
#include <cstdint>
#include <span>

namespace inputnext::adapters::native::testing {

struct VirtualAllocationRange {
    std::size_t offset{};
    std::size_t size{};
};

/// RAII owner for private `VirtualAlloc` memory blocks used in native tests.
class ScopedVirtualAllocation final {
public:
    ScopedVirtualAllocation(std::size_t size, DWORD protect) noexcept
        : ScopedVirtualAllocation(AllocationParams{
              .size = size,
              .allocation_type = MEM_RESERVE | MEM_COMMIT,
              .protect = protect,
          }) {}

    [[nodiscard]] static ScopedVirtualAllocation reserve(std::size_t size, DWORD protect) noexcept {
        return ScopedVirtualAllocation{AllocationParams{
            .size = size,
            .allocation_type = MEM_RESERVE,
            .protect = protect,
        }};
    }

    ~ScopedVirtualAllocation() noexcept {
        if (base_ != nullptr) {
            static_cast<void>(VirtualFree(base_, 0U, MEM_RELEASE));
        }
    }

    ScopedVirtualAllocation(const ScopedVirtualAllocation&) = delete;
    ScopedVirtualAllocation& operator=(const ScopedVirtualAllocation&) = delete;
    ScopedVirtualAllocation(ScopedVirtualAllocation&&) = delete;
    ScopedVirtualAllocation& operator=(ScopedVirtualAllocation&&) = delete;

    [[nodiscard]] std::byte* data() const noexcept { return base_; }

    [[nodiscard]] std::size_t size() const noexcept { return size_; }

    [[nodiscard]] std::span<std::byte> span() const noexcept {
        return base_ != nullptr ? std::span<std::byte>{base_, size_} : std::span<std::byte>{};
    }

    [[nodiscard]] std::uintptr_t address() const noexcept {
        return reinterpret_cast<std::uintptr_t>(base_);
    }

    [[nodiscard]] bool protect(VirtualAllocationRange range, DWORD new_protection) const noexcept {
        if (base_ == nullptr || range.size == 0U || range.offset > size_ ||
            range.size > size_ - range.offset) {
            return false;
        }
        DWORD previous_protect{};
        return VirtualProtect(base_ + range.offset,
                   range.size,
                   new_protection,
                   &previous_protect) != FALSE;
    }

    [[nodiscard]] bool protect(DWORD new_protection) const noexcept {
        return protect({.offset = 0U, .size = size_}, new_protection);
    }

private:
    struct AllocationParams {
        std::size_t size{};
        DWORD allocation_type{};
        DWORD protect{};
    };

    explicit ScopedVirtualAllocation(AllocationParams params) noexcept
        : base_(static_cast<std::byte*>(
              VirtualAlloc(nullptr, params.size, params.allocation_type, params.protect))),
          size_(base_ != nullptr ? params.size : 0U) {}

    std::byte* base_{};
    std::size_t size_{};
};

} // namespace inputnext::adapters::native::testing
