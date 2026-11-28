#include "common/native/byte_patch.hpp"
#include "common/native/byte_patch_transaction.hpp"

#include <catch2/catch_test_macros.hpp>

// Include after Catch2 headers because these pull <Windows.h>.
#include "common/native/module_memory.hpp"
#include "common/native/windows_byte_patch.hpp"

#include <Windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace {

using inputnext::adapters::native::accessible_module_range;
using inputnext::adapters::native::apply_byte_patch_transaction;
using inputnext::adapters::native::BytePatchTarget;
using inputnext::adapters::native::ByteWindowView;
using inputnext::adapters::native::ExecutableCodeRange;
using inputnext::adapters::native::MemoryAccess;
using inputnext::adapters::native::PatchByteState;
using inputnext::adapters::native::PatchTransactionStatus;
using inputnext::adapters::native::ProtectedCodeByteBackend;

class ScopedVirtualAllocation final {
public:
    ScopedVirtualAllocation(std::size_t size, DWORD allocation_type, DWORD protect) noexcept
        : base_(static_cast<std::byte*>(VirtualAlloc(nullptr, size, allocation_type, protect))) {}

    ~ScopedVirtualAllocation() noexcept {
        if (base_) {
            VirtualFree(base_, 0U, MEM_RELEASE);
        }
    }

    ScopedVirtualAllocation(const ScopedVirtualAllocation&) = delete;
    ScopedVirtualAllocation& operator=(const ScopedVirtualAllocation&) = delete;
    ScopedVirtualAllocation(ScopedVirtualAllocation&&) = delete;
    ScopedVirtualAllocation& operator=(ScopedVirtualAllocation&&) = delete;

    [[nodiscard]] std::byte* data() const noexcept { return base_; }

    [[nodiscard]] std::uintptr_t address() const noexcept {
        return reinterpret_cast<std::uintptr_t>(base_);
    }

private:
    std::byte* base_{};
};

} // namespace

TEST_CASE("common.module_memory.accessible_module_range", "[unit][common][module_memory]") {
    constexpr std::size_t page_size = 0x1000U;

    SECTION("allows PAGE_EXECUTE_READ inside owning module and rejects invalid states") {
        const ScopedVirtualAllocation exec_block{page_size,
            MEM_COMMIT | MEM_RESERVE,
            PAGE_EXECUTE_READ};
        REQUIRE(exec_block.data() != nullptr);
        CHECK(accessible_module_range(exec_block.data(),
            exec_block.address(),
            85U,
            MemoryAccess::readable_executable));
        CHECK(accessible_module_range(exec_block.data(),
            exec_block.address(),
            85U,
            MemoryAccess::readable));

        const ScopedVirtualAllocation other_block{page_size,
            MEM_COMMIT | MEM_RESERVE,
            PAGE_EXECUTE_READ};
        REQUIRE(other_block.data() != nullptr);
        CHECK_FALSE(accessible_module_range(other_block.data(),
            exec_block.address(),
            85U,
            MemoryAccess::readable_executable));

        const ScopedVirtualAllocation reserved_only{page_size, MEM_RESERVE, PAGE_NOACCESS};
        REQUIRE(reserved_only.data() != nullptr);
        CHECK_FALSE(accessible_module_range(reserved_only.data(),
            reserved_only.address(),
            85U,
            MemoryAccess::readable_executable));
        CHECK_FALSE(accessible_module_range(reserved_only.data(),
            reserved_only.address(),
            85U,
            MemoryAccess::readable));

        const ScopedVirtualAllocation noaccess_block{page_size,
            MEM_COMMIT | MEM_RESERVE,
            PAGE_NOACCESS};
        REQUIRE(noaccess_block.data() != nullptr);
        CHECK_FALSE(accessible_module_range(noaccess_block.data(),
            noaccess_block.address(),
            85U,
            MemoryAccess::readable_executable));
        CHECK_FALSE(accessible_module_range(noaccess_block.data(),
            noaccess_block.address(),
            85U,
            MemoryAccess::readable));

        const ScopedVirtualAllocation guard_block{page_size,
            MEM_COMMIT | MEM_RESERVE,
            PAGE_EXECUTE_READ | PAGE_GUARD};
        REQUIRE(guard_block.data() != nullptr);
        CHECK_FALSE(accessible_module_range(guard_block.data(),
            guard_block.address(),
            85U,
            MemoryAccess::readable_executable));
        CHECK_FALSE(accessible_module_range(guard_block.data(),
            guard_block.address(),
            85U,
            MemoryAccess::readable));

        const ScopedVirtualAllocation readonly_block{page_size,
            MEM_COMMIT | MEM_RESERVE,
            PAGE_READONLY};
        REQUIRE(readonly_block.data() != nullptr);
        CHECK(accessible_module_range(readonly_block.data(),
            readonly_block.address(),
            85U,
            MemoryAccess::readable));
        CHECK_FALSE(accessible_module_range(readonly_block.data(),
            readonly_block.address(),
            85U,
            MemoryAccess::readable_executable));
        CHECK_FALSE(accessible_module_range(readonly_block.data(),
            readonly_block.address(),
            85U,
            MemoryAccess::readable_writable));

        const ScopedVirtualAllocation writable_block{page_size,
            MEM_COMMIT | MEM_RESERVE,
            PAGE_READWRITE};
        REQUIRE(writable_block.data() != nullptr);
        CHECK(accessible_module_range(writable_block.data(),
            writable_block.address(),
            85U,
            MemoryAccess::readable_writable));
    }

    SECTION("rejects null inputs, zero sizes, and range overflow") {
        const ScopedVirtualAllocation valid_block{page_size,
            MEM_COMMIT | MEM_RESERVE,
            PAGE_EXECUTE_READ};
        REQUIRE(valid_block.data() != nullptr);

        CHECK_FALSE(accessible_module_range(nullptr,
            valid_block.address(),
            85U,
            MemoryAccess::readable_executable));
        CHECK_FALSE(accessible_module_range(valid_block.data(),
            0U,
            85U,
            MemoryAccess::readable_executable));
        CHECK_FALSE(accessible_module_range(valid_block.data(),
            valid_block.address(),
            0U,
            MemoryAccess::readable_executable));
        CHECK_FALSE(accessible_module_range(valid_block.data(),
            std::numeric_limits<std::uintptr_t>::max() - 32U,
            64U,
            MemoryAccess::readable_executable));
    }

    SECTION("allows straddling two accessible regions and rejects partially inaccessible ranges") {
        const ScopedVirtualAllocation two_pages{page_size * 2U,
            MEM_COMMIT | MEM_RESERVE,
            PAGE_EXECUTE_READ};
        REQUIRE(two_pages.data() != nullptr);

        DWORD ignored{};
        REQUIRE(VirtualProtect(two_pages.data() + page_size,
                    page_size,
                    PAGE_EXECUTE_READWRITE,
                    &ignored) != FALSE);

        MEMORY_BASIC_INFORMATION first_mbi{};
        MEMORY_BASIC_INFORMATION second_mbi{};
        REQUIRE(VirtualQuery(two_pages.data(), &first_mbi, sizeof(first_mbi)) == sizeof(first_mbi));
        REQUIRE(VirtualQuery(two_pages.data() + page_size, &second_mbi, sizeof(second_mbi)) ==
                sizeof(second_mbi));
        REQUIRE(first_mbi.RegionSize == page_size);
        REQUIRE(second_mbi.RegionSize == page_size);
        REQUIRE(first_mbi.AllocationBase == two_pages.data());
        REQUIRE(second_mbi.AllocationBase == two_pages.data());

        const std::uintptr_t cross_boundary = two_pages.address() + page_size - 64U;
        CHECK(accessible_module_range(two_pages.data(),
            cross_boundary,
            128U,
            MemoryAccess::readable_executable));

        REQUIRE(VirtualProtect(two_pages.data() + page_size, page_size, PAGE_NOACCESS, &ignored) !=
                FALSE);
        CHECK_FALSE(accessible_module_range(two_pages.data(),
            cross_boundary,
            128U,
            MemoryAccess::readable_executable));

        REQUIRE(VirtualProtect(two_pages.data() + page_size,
                    page_size,
                    PAGE_EXECUTE_READ | PAGE_GUARD,
                    &ignored) != FALSE);
        CHECK_FALSE(accessible_module_range(two_pages.data(),
            cross_boundary,
            128U,
            MemoryAccess::readable_executable));
    }
}

TEST_CASE("common.windows_byte_patch.requires_distinct_os_pages_for_writes",
    "[unit][common][byte_patch]") {
    SYSTEM_INFO system_info{};
    GetSystemInfo(&system_info);
    const auto page_size = static_cast<std::size_t>(system_info.dwPageSize);
    REQUIRE(page_size >= 64U);

    const ScopedVirtualAllocation two_pages{page_size * 2U,
        MEM_COMMIT | MEM_RESERVE,
        PAGE_READWRITE};
    REQUIRE(two_pages.data() != nullptr);

    constexpr std::uint8_t original_opcode_value{0x77U};
    constexpr std::byte original_opcode{original_opcode_value};
    constexpr std::byte patched_opcode{0x75U};
    constexpr std::array<std::uint8_t, 2> opcode_first{original_opcode_value, 0U};
    constexpr std::array<std::uint8_t, 2> opcode_last{0U, original_opcode_value};
    two_pages.data()[4U] = original_opcode;
    two_pages.data()[page_size - 4U] = original_opcode;
    two_pages.data()[page_size - 1U] = original_opcode;
    two_pages.data()[page_size] = original_opcode;

    DWORD ignored{};
    REQUIRE(VirtualProtect(two_pages.data(), page_size * 2U, PAGE_EXECUTE_READ, &ignored) != FALSE);

    const ExecutableCodeRange range{
        .base_address = two_pages.address(),
        .size = page_size * 2U,
    };

    SECTION("shared page blocks writes but permits verification of an existing patch") {
        const std::array<BytePatchTarget, 2U> same_page_targets{
            BytePatchTarget{
                .address = two_pages.address() + 4U,
                .expected_original = original_opcode,
                .patched_value = patched_opcode,
            },
            BytePatchTarget{
                .address = two_pages.address() + page_size - 4U,
                .expected_original = original_opcode,
                .patched_value = patched_opcode,
            },
        };
        const std::array same_page_windows{
            ByteWindowView{.base_address = same_page_targets[0].address,
                .expected_bytes = opcode_first,
                .patch_offset = 0U},
            ByteWindowView{.base_address = same_page_targets[1].address,
                .expected_bytes = opcode_first,
                .patch_offset = 0U},
        };
        ProtectedCodeByteBackend<2U> backend{};
        const auto report =
            apply_byte_patch_transaction(same_page_targets, same_page_windows, range, backend);
        CHECK(report.status == PatchTransactionStatus::rejected_plan);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(two_pages.data()[4U] == original_opcode);
        CHECK(two_pages.data()[page_size - 4U] == original_opcode);

        MEMORY_BASIC_INFORMATION mbi{};
        REQUIRE(VirtualQuery(two_pages.data(), &mbi, sizeof(mbi)) == sizeof(mbi));
        CHECK(mbi.Protect == PAGE_EXECUTE_READ);

        REQUIRE(VirtualProtect(two_pages.data(), page_size, PAGE_READWRITE, &ignored) != FALSE);
        two_pages.data()[4U] = patched_opcode;
        two_pages.data()[page_size - 4U] = patched_opcode;
        REQUIRE(VirtualProtect(two_pages.data(), page_size, PAGE_EXECUTE_READ, &ignored) != FALSE);

        const auto verified =
            apply_byte_patch_transaction(same_page_targets, same_page_windows, range, backend);
        CHECK(verified.status == PatchTransactionStatus::already_patched);
        CHECK(verified.byte_state == PatchByteState::patched);
        REQUIRE(VirtualQuery(two_pages.data(), &mbi, sizeof(mbi)) == sizeof(mbi));
        CHECK(mbi.Protect == PAGE_EXECUTE_READ);
    }

    SECTION("accepts targets on adjacent OS pages right across the page boundary") {
        const std::array<BytePatchTarget, 2U> cross_page_targets{
            BytePatchTarget{
                .address = two_pages.address() + page_size - 1U,
                .expected_original = original_opcode,
                .patched_value = patched_opcode,
            },
            BytePatchTarget{
                .address = two_pages.address() + page_size,
                .expected_original = original_opcode,
                .patched_value = patched_opcode,
            },
        };
        const std::array cross_page_windows{
            ByteWindowView{.base_address = cross_page_targets[0].address - 1U,
                .expected_bytes = opcode_last,
                .patch_offset = 1U},
            ByteWindowView{.base_address = cross_page_targets[1].address,
                .expected_bytes = opcode_first,
                .patch_offset = 0U},
        };
        ProtectedCodeByteBackend<2U> backend{};
        const auto first_apply =
            apply_byte_patch_transaction(cross_page_targets, cross_page_windows, range, backend);
        REQUIRE(first_apply.status == PatchTransactionStatus::applied);
        CHECK(first_apply.byte_state == PatchByteState::patched);
        CHECK(first_apply.all_caches_flushed);
        CHECK(first_apply.all_protections_restored);
        CHECK(two_pages.data()[page_size - 1U] == patched_opcode);
        CHECK(two_pages.data()[page_size] == patched_opcode);

        const auto second_apply =
            apply_byte_patch_transaction(cross_page_targets, cross_page_windows, range, backend);
        CHECK(second_apply.status == PatchTransactionStatus::already_patched);
        CHECK(second_apply.byte_state == PatchByteState::patched);

        MEMORY_BASIC_INFORMATION mbi_first{};
        MEMORY_BASIC_INFORMATION mbi_second{};
        REQUIRE(VirtualQuery(two_pages.data(), &mbi_first, sizeof(mbi_first)) == sizeof(mbi_first));
        REQUIRE(VirtualQuery(two_pages.data() + page_size, &mbi_second, sizeof(mbi_second)) ==
                sizeof(mbi_second));
        CHECK(mbi_first.Protect == PAGE_EXECUTE_READ);
        CHECK(mbi_second.Protect == PAGE_EXECUTE_READ);
    }
}
