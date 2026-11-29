#include "common/native/byte_patch.hpp"
#include "common/native/pe_image.hpp"
#include "keyboard_bypass_test_support.hpp"
#include "native/keyboard_bypass_plan.hpp"

#include <catch2/catch_test_macros.hpp>

// Include after Catch2 headers because these pull <Windows.h>.
#include "common/native/module_memory.hpp"
#include "common/native/windows_byte_patch.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace {

using namespace inputnext::adapters::native;
using namespace skyrim_adapter::native;
using namespace skyrim_adapter::native::tests;

static_assert(BytePatchBackend<ProtectedCodeByteBackend<required_gate_count>>);

class ScopedSparsePe32Image final {
public:
    static constexpr std::uint32_t page_size = 0x1000U;
    static constexpr std::uint32_t code_page_rva = 0x00667000U;
    static constexpr std::uint32_t image_size = code_page_rva + page_size;

    ScopedSparsePe32Image() noexcept
        : base_(static_cast<std::byte*>(
              VirtualAlloc(nullptr, image_size, MEM_RESERVE, PAGE_NOACCESS))) {}

    ~ScopedSparsePe32Image() noexcept {
        if (base_) {
            VirtualFree(base_, 0U, MEM_RELEASE);
        }
    }

    ScopedSparsePe32Image(const ScopedSparsePe32Image&) = delete;
    ScopedSparsePe32Image& operator=(const ScopedSparsePe32Image&) = delete;
    ScopedSparsePe32Image(ScopedSparsePe32Image&&) = delete;
    ScopedSparsePe32Image& operator=(ScopedSparsePe32Image&&) = delete;

    [[nodiscard]] bool initialize() const {
        if (!base_) {
            return false;
        }
        auto* header_page =
            static_cast<std::byte*>(VirtualAlloc(base_, page_size, MEM_COMMIT, PAGE_READWRITE));
        auto* code_page = static_cast<std::byte*>(
            VirtualAlloc(base_ + code_page_rva, page_size, MEM_COMMIT, PAGE_READWRITE));
        if (!header_page || !code_page) {
            return false;
        }

        constexpr std::array code_sections{
            SyntheticSectionSpec{
                .virtual_size = page_size,
                .virtual_address = code_page_rva,
                .raw_size = page_size,
                .characteristics = image_section_execute | image_section_read,
            },
        };
        const auto headers = build_synthetic_pe32(code_sections, {.size_of_image = image_size});
        std::memcpy(header_page, headers.data(), std::min<std::size_t>(headers.size(), page_size));

        const std::span<std::byte> code_span{code_page, page_size};
        std::ranges::fill(code_span, std::byte{0xCCU});
        const auto window_offset =
            static_cast<std::size_t>(control_map_gate_signature.window_rva - code_page_rva);
        const auto& window = control_map_gate_signature.expected_window;
        for (std::size_t index = 0U; index < window.size(); ++index) {
            code_span[window_offset + index] = std::byte{window[index]};
        }

        DWORD ignored{};
        return VirtualProtect(header_page, page_size, PAGE_READONLY, &ignored) != FALSE &&
               VirtualProtect(code_page, page_size, PAGE_EXECUTE_READ, &ignored) != FALSE;
    }

    [[nodiscard]] const std::byte* data() const noexcept { return base_; }

    [[nodiscard]] const std::byte* code_page() const noexcept {
        return base_ ? (base_ + code_page_rva) : nullptr;
    }

private:
    std::byte* base_{};
};

} // namespace

TEST_CASE("skyrim_le.keyboard_bypass.applies_on_real_execute_read_memory_and_idempotent",
    "[unit][skyrim_le][keyboard_bypass]") {
    const ScopedSparsePe32Image image{};
    REQUIRE(image.initialize());

    std::array<ImageSectionRange, pe_max_sections> section_storage{};
    PeImageSummary summary{};
    REQUIRE(parse_pe32_sections(std::span<const std::byte>{image.data(), pe_header_probe_size},
                section_storage,
                summary) == PeParseStatus::ok);
    CHECK(summary.image_size == ScopedSparsePe32Image::image_size);
    REQUIRE(summary.section_count == 1U);

    const std::span<const ImageSectionRange> sections{section_storage.data(),
        summary.section_count};
    const auto image_base = reinterpret_cast<std::uintptr_t>(image.data());
    REQUIRE(accessible_module_range(image.data(),
        image_base,
        pe_header_probe_size,
        MemoryAccess::readable));
    REQUIRE(accessible_module_range(image.data(),
        image_base + control_map_gate_signature.window_rva,
        control_map_gate_signature.expected_window.size(),
        MemoryAccess::readable_executable));

    const std::span<const std::byte> full_image{image.data(), summary.image_size};
    const auto plan = plan_control_map_keyboard_bypass(full_image, sections);
    REQUIRE(plan.status == ControlMapPlanStatus::ready_to_patch);
    CHECK(plan.patch_rva == 0x00667192U);

    ProtectedCodeByteBackend<required_gate_count> backend{};
    const ControlMapPatchTarget target{
        .image_base = reinterpret_cast<std::uintptr_t>(image.data()),
        .image_size = summary.image_size,
        .sections = sections,
    };
    const auto report = apply_control_map_keyboard_bypass(plan, target, backend);

    REQUIRE(report.status == PatchTransactionStatus::applied);
    CHECK(report.byte_state == PatchByteState::patched);
    CHECK(report.all_caches_flushed);
    CHECK(report.all_protections_restored);
    CHECK(report.apply_win32_error == 0U);
    CHECK(report.rollback_win32_error == 0U);
    for (std::size_t index = 0U; index < control_map_gate_signature.expected_window.size();
        ++index) {
        const auto rva = static_cast<std::size_t>(control_map_gate_signature.window_rva) + index;
        const auto expected = (index == control_map_gate_signature.patch_offset)
                                  ? patched_jmp_opcode
                                  : control_map_gate_signature.expected_window[index];
        CHECK(image.data()[rva] == std::byte{expected});
    }

    MEMORY_BASIC_INFORMATION mbi{};
    REQUIRE(VirtualQuery(image.code_page(), &mbi, sizeof(mbi)) == sizeof(mbi));
    CHECK(mbi.Protect == PAGE_EXECUTE_READ);

    const auto second_apply = apply_control_map_keyboard_bypass(plan, target, backend);
    CHECK(second_apply.status == PatchTransactionStatus::already_patched);
    CHECK(second_apply.byte_state == PatchByteState::patched);
    CHECK(second_apply.all_protections_restored);

    const auto replan = plan_control_map_keyboard_bypass(full_image, sections);
    REQUIRE(replan.status == ControlMapPlanStatus::already_patched);
    const auto replan_apply = apply_control_map_keyboard_bypass(replan, target, backend);
    CHECK(replan_apply.status == PatchTransactionStatus::already_patched);
    CHECK(replan_apply.byte_state == PatchByteState::patched);
    CHECK(image.data()[0x00667192U] == std::byte{patched_jmp_opcode});
}
