#include "common/native/byte_patch.hpp"
#include "keyboard_bypass_test_support.hpp"
#include "native/keyboard_bypass_plan.hpp"
#include "native/keyboard_bypass_scan.hpp"

#include <catch2/catch_test_macros.hpp>

// Include after Catch2 headers because this pulls <Windows.h>.
#include "common/native/windows_byte_patch.hpp"

#include <Windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace {

using namespace inputnext::adapters::native;
using namespace skyrim_adapter::native;
using namespace skyrim_adapter::native::tests;

static_assert(BytePatchBackend<ProtectedCodeByteBackend<required_gate_count>>);

class ScopedExecutablePages final {
public:
    explicit ScopedExecutablePages(std::size_t size) noexcept
        : size_(size),
          memory_(static_cast<std::byte*>(
              VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE))) {}

    ~ScopedExecutablePages() noexcept {
        if (memory_) {
            VirtualFree(memory_, 0U, MEM_RELEASE);
        }
    }

    ScopedExecutablePages(const ScopedExecutablePages&) = delete;
    ScopedExecutablePages& operator=(const ScopedExecutablePages&) = delete;
    ScopedExecutablePages(ScopedExecutablePages&&) = delete;
    ScopedExecutablePages& operator=(ScopedExecutablePages&&) = delete;

    [[nodiscard]] bool lock_execute_read() const noexcept {
        if (!memory_) {
            return false;
        }
        DWORD ignored{};
        return VirtualProtect(memory_, size_, PAGE_EXECUTE_READ, &ignored) != FALSE;
    }

    [[nodiscard]] std::byte* data() const noexcept { return memory_; }

    [[nodiscard]] std::size_t size() const noexcept { return size_; }

private:
    std::size_t size_{};
    std::byte* memory_{};
};

} // namespace

TEST_CASE("skyrim_se.keyboard_bypass.applies_on_execute_read_memory_and_is_idempotent",
    "[unit][skyrim_se][keyboard_bypass]") {
    SYSTEM_INFO system_info{};
    GetSystemInfo(&system_info);
    const auto page_size = static_cast<std::size_t>(system_info.dwPageSize);
    REQUIRE(page_size >= 4096U);

    const ScopedExecutablePages pages{page_size * 3U};
    REQUIRE(pages.data() != nullptr);

    auto staging = make_verified_code();
    std::ranges::copy(staging, pages.data());
    REQUIRE(pages.lock_execute_read());

    const auto base = reinterpret_cast<std::uintptr_t>(pages.data());
    const std::span<const std::byte> code_bytes{pages.data(), pages.size()};
    const auto plan = plan_control_map_keyboard_bypass(ControlMapCodeView{
        .code_bytes = code_bytes,
        .code_rva = test_text_rva,
        .version = verified_keyboard_bypass_version,
    });
    REQUIRE(plan.status == ControlMapPlanStatus::ready_to_patch);
    REQUIRE(plan.matched_count == required_gate_count);
    CHECK(plan.gates[0].patch_rva() == 0x00CEF731U);
    CHECK(plan.gates[1].patch_rva() == 0x00CF110BU);

    ProtectedCodeByteBackend<required_gate_count> backend{};
    const ControlMapPatchTarget patch_target{
        .code_base_address = base,
        .code_rva = test_text_rva,
        .code_size = pages.size(),
    };
    const auto report = apply_control_map_keyboard_bypass(plan, patch_target, backend);

    REQUIRE(report.status == PatchTransactionStatus::applied);
    CHECK(report.byte_state == PatchByteState::patched);
    CHECK(report.all_caches_flushed);
    CHECK(report.all_protections_restored);
    CHECK(report.apply_win32_error == 0U);
    CHECK(report.rollback_win32_error == 0U);

    for (std::size_t index = 0U; index < staging.size(); ++index) {
        const bool patch_byte =
            (index == signature_offset(0U) + keyboard_gate_signatures[0].patch_offset) ||
            (index == signature_offset(1U) + keyboard_gate_signatures[1].patch_offset);
        CHECK(code_bytes[index] == (patch_byte ? std::byte{patched_jne_opcode} : staging[index]));
    }

    for (const std::size_t patch_index : {0U, 1U}) {
        MEMORY_BASIC_INFORMATION mbi{};
        auto const* patch_address = pages.data() + signature_offset(patch_index) +
                                    keyboard_gate_signatures[patch_index].patch_offset;
        REQUIRE(VirtualQuery(patch_address, &mbi, sizeof(mbi)) == sizeof(mbi));
        CHECK(mbi.Protect == PAGE_EXECUTE_READ);
    }

    const auto stale_apply = apply_control_map_keyboard_bypass(plan, patch_target, backend);
    CHECK(stale_apply.status == PatchTransactionStatus::already_patched);
    CHECK(stale_apply.byte_state == PatchByteState::patched);

    const auto patched_rescan = plan_control_map_keyboard_bypass(ControlMapCodeView{
        .code_bytes = code_bytes,
        .code_rva = test_text_rva,
        .version = verified_keyboard_bypass_version,
    });
    REQUIRE(patched_rescan.status == ControlMapPlanStatus::already_patched);

    const auto verified_patched =
        apply_control_map_keyboard_bypass(patched_rescan, patch_target, backend);
    CHECK(verified_patched.status == PatchTransactionStatus::already_patched);
    CHECK(verified_patched.byte_state == PatchByteState::patched);
}
