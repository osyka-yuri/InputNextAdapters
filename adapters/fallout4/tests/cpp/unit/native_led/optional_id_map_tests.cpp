#include "common/native/pe_image.hpp"
#include "native/optional_id_map.hpp"
#include "native/radiation_factory.hpp"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

// Include after Catch2 headers because these pull <Windows.h>.
#include "common/native/module_memory.hpp"
#include "common/tests/native/virtual_allocation.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace {

using namespace fallout4_adapter::native;
using inputnext::adapters::native::image_section_execute;
using inputnext::adapters::native::image_section_read;
using inputnext::adapters::native::image_section_write;
using inputnext::adapters::native::ImageSectionRange;
using inputnext::adapters::native::pe_span_memory_accessible;
using inputnext::adapters::native::PeAddressKind;
using inputnext::adapters::native::PeMemoryAccess;
using inputnext::adapters::native::PeRvaExtent;
using inputnext::adapters::native::testing::ScopedVirtualAllocation;

void check(bool condition, const char* message) {
    INFO(message);
    CHECK(condition);
}

[[nodiscard]] PeMemoryAccess allow_all_optional_memory() noexcept {
    return PeMemoryAccess{
        .accessible = [](const void* /*context*/,
                          PeRvaExtent extent,
                          PeAddressKind /*kind*/) noexcept { return extent.size != 0U; },
        .context = nullptr,
    };
}

} // namespace

TEST_CASE("fallout4.native_led.optional_id_map.presence_and_section_permissions",
    "[unit][fallout4][native_led]") {
    constexpr std::array mappings{
        OptionalIdMapping{.id = 101U, .offset = 0x110U},
        OptionalIdMapping{.id = 102U, .offset = 0x220U},
        OptionalIdMapping{.id = 103U, .offset = 0x230U},
    };
    constexpr std::array sections{
        ImageSectionRange{.rva = 0x100U,
            .size = 0x80U,
            .characteristics = image_section_read | image_section_execute},
        ImageSectionRange{.rva = 0x200U,
            .size = 0x80U,
            .characteristics = image_section_read | image_section_write},
    };
    constexpr std::array requests{
        OptionalAddressRequest{.id = 101U, .width = 1U, .kind = PeAddressKind::code},
        OptionalAddressRequest{.id = 102U, .width = 8U, .kind = PeAddressKind::data},
        OptionalAddressRequest{.id = 103U, .width = 8U, .kind = PeAddressKind::code},
        OptionalAddressRequest{.id = 104U, .width = 8U, .kind = PeAddressKind::data},
    };
    const auto result = resolve_optional_addresses(mappings,
        std::span{sections},
        0x1000U,
        requests,
        allow_all_optional_memory());
    check(result.available[0] && result.rvas[0] == 0x110U,
        "code IDs resolve only into a readable executable section");
    check(result.available[1] && result.rvas[1] == 0x220U,
        "data IDs resolve only into readable non-executable data");
    check(!result.available[2], "a code ID mapped into a data section is rejected");
    check(!result.available[3] && result.rvas[3] == 0U,
        "missing IDs remain unavailable without a fatal lookup");
}

TEST_CASE("fallout4.native_led.optional_id_map.data_slot_alignment_and_bounds",
    "[unit][fallout4][native_led]") {
    alignas(alignof(void*)) std::array<std::byte, 32> storage{};
    const std::span<const std::byte> image{storage};
    check(aligned_image_slot<void*>(image, 0U) ==
              reinterpret_cast<const void* const*>(storage.data()),
        "aligned RVA at image start returns typed pointer slot");
    check(aligned_image_slot<void*>(image, 16U) ==
              reinterpret_cast<const void* const*>(storage.data() + 16U),
        "aligned interior RVA returns typed pointer slot");
    constexpr auto pointer_size = static_cast<std::uint32_t>(sizeof(void*));
    for (std::uint32_t skew = 1U; skew < pointer_size; ++skew) {
        check(aligned_image_slot<void*>(image, skew) == nullptr,
            "unaligned data slot RVA is rejected");
    }

    const auto shifted = image.subspan(1U);
    check(aligned_image_slot<void*>(shifted, 0U) == nullptr,
        "misaligned image base address fails target pointer alignment");
    check(aligned_image_slot<void*>(shifted, pointer_size - 1U) != nullptr,
        "compensated aligned address passes runtime pointer alignment");

    const auto exact_end_rva = static_cast<std::uint32_t>(storage.size() - sizeof(void*));
    check(aligned_image_slot<void*>(image, exact_end_rva) != nullptr &&
              aligned_image_slot<void*>(image, exact_end_rva + 1U) == nullptr &&
              aligned_image_slot<void*>(image, exact_end_rva + pointer_size) == nullptr,
        "pointer slot bounds require the full pointer width inside the image span");
    check(aligned_image_slot<void*>(image.first(storage.size() - 1U), exact_end_rva) == nullptr,
        "aligned slot extending beyond the image is rejected");
}

TEST_CASE("fallout4.native_led.optional_id_map.radiation_bindings_section_constraints",
    "[unit][fallout4][native_led]") {
    constexpr std::array mappings{
        OptionalIdMapping{.id = 1001U, .offset = 0x110U},    // IsSneaking
        OptionalIdMapping{.id = 1002U, .offset = 0x310U},    // ProcessLists::Singleton
        OptionalIdMapping{.id = 1003U, .offset = 0x120U},    // RequestHighestDetectionLevel
        OptionalIdMapping{.id = 4803487U, .offset = 0x410U}, // CurrentRadiationSourceCount slot
        OptionalIdMapping{.id = 4796078U, .offset = 0x320U}, // BSTGlobalEvent::Singleton
        OptionalIdMapping{.id = 2248914U, .offset = 0x140U}, // Radiation factory helper
    };
    constexpr std::array sections{
        ImageSectionRange{.rva = 0x100U,
            .size = 0x180U,
            .characteristics = image_section_read | image_section_execute},
        ImageSectionRange{.rva = 0x300U, .size = 0x80U, .characteristics = image_section_read},
        ImageSectionRange{.rva = 0x400U,
            .size = 0x80U,
            .characteristics = image_section_read | image_section_write},
    };
    constexpr std::array led_requests{
        OptionalAddressRequest{.id = 1001U, .width = 1U, .kind = PeAddressKind::code},
        OptionalAddressRequest{.id = 1002U, .width = 8U, .kind = PeAddressKind::data},
        OptionalAddressRequest{.id = 1003U, .width = 1U, .kind = PeAddressKind::code},
        OptionalAddressRequest{.id = 4803487U, .width = 8U, .kind = PeAddressKind::writable_data},
        OptionalAddressRequest{.id = 4796078U, .width = 8U, .kind = PeAddressKind::data},
        OptionalAddressRequest{.id = 2248914U,
            .width = ae_radiation_factory_expected_size,
            .kind = PeAddressKind::code},
    };

    const auto full = resolve_optional_addresses(mappings,
        std::span{sections},
        0x1000U,
        led_requests,
        allow_all_optional_memory());
    check(full.available[3] && full.rvas[3] == 0x410U && full.available[4] &&
              full.rvas[4] == 0x320U && full.available[5] && full.rvas[5] == 0x140U,
        "radiation source slot, global singleton, and full-width engine factory helper resolve "
        "only in their respective writable data, data, and executable code sections");

    constexpr std::uint32_t exact_fit_rva = 0x280U - ae_radiation_factory_expected_size;
    constexpr std::array exact_fit_mappings{
        OptionalIdMapping{.id = 4803487U, .offset = 0x410U},
        OptionalIdMapping{.id = 4796078U, .offset = 0x320U},
        OptionalIdMapping{.id = 2248914U, .offset = exact_fit_rva},
    };
    const auto exact_fit = resolve_optional_addresses(exact_fit_mappings,
        std::span{sections},
        0x1000U,
        led_requests,
        allow_all_optional_memory());
    check(exact_fit.available[5] && exact_fit.rvas[5] == exact_fit_rva,
        "factory helper ending exactly at the executable section boundary is accepted");

    constexpr std::array overflowing_mappings{
        OptionalIdMapping{.id = 4803487U, .offset = 0x410U},
        OptionalIdMapping{.id = 4796078U, .offset = 0x320U},
        OptionalIdMapping{.id = 2248914U,
            .offset = exact_fit_rva + 1U}, // starts in .text, overflows
    };
    const auto overflowed = resolve_optional_addresses(overflowing_mappings,
        std::span{sections},
        0x1000U,
        led_requests,
        allow_all_optional_memory());
    check(overflowed.rvas[5] == exact_fit_rva + 1U && !overflowed.available[5],
        "factory helper starting inside .text whose 0xC7 span overflows section bounds is "
        "rejected");

    constexpr std::array misclassified_mappings{
        OptionalIdMapping{.id = 4803487U, .offset = 0x310U}, // read-only section
        OptionalIdMapping{.id = 4796078U, .offset = 0x320U},
        OptionalIdMapping{.id = 2248914U, .offset = 0x420U}, // writable data instead of code
    };
    const auto rejected = resolve_optional_addresses(misclassified_mappings,
        std::span{sections},
        0x1000U,
        led_requests,
        allow_all_optional_memory());
    check(!rejected.available[3] && !rejected.available[5] && rejected.available[4],
        "radiation source slot in read-only memory and factory helper outside .text are rejected");
}

TEST_CASE("fallout4.native_led.optional_id_map.os_page_protection_gates_optional_ids",
    "[unit][fallout4][native_led]") {
    const ScopedVirtualAllocation guard{0x4000U, PAGE_READWRITE};
    REQUIRE(guard.data() != nullptr);

    const std::array<ImageSectionRange, 3U> vm_sections{
        ImageSectionRange{.rva = 0x100U,
            .size = 0x1300U,
            .characteristics = image_section_read | image_section_execute},
        ImageSectionRange{.rva = 0x2000U, .size = 0x500U, .characteristics = image_section_read},
        ImageSectionRange{.rva = 0x3000U,
            .size = 0x500U,
            .characteristics = image_section_read | image_section_write},
    };
    const std::span<std::byte> vm_image = guard.span();
    std::ranges::fill(vm_image, std::byte{0xCC});

    REQUIRE(guard.protect({.offset = 0x1000U, .size = 0x1000U}, PAGE_EXECUTE_READ));
    REQUIRE(guard.protect({.offset = 0x2000U, .size = 0x1000U}, PAGE_READONLY));
    REQUIRE(guard.protect({.offset = 0x3000U, .size = 0x1000U}, PAGE_READWRITE));

    const PeMemoryAccess os_optional_memory{
        .accessible = &pe_span_memory_accessible,
        .context = std::addressof(vm_image),
    };

    constexpr std::array<OptionalIdMapping, 5U> vm_opt_mappings{
        OptionalIdMapping{.id = 1U, .offset = 0x1000U},
        OptionalIdMapping{.id = 2U, .offset = 0x2010U},
        OptionalIdMapping{.id = 3U, .offset = 0x1040U},
        OptionalIdMapping{.id = 4U, .offset = 0x3010U},
        OptionalIdMapping{.id = 5U, .offset = 0x2040U},
    };
    constexpr std::array<OptionalAddressRequest, 5U> vm_opt_requests{
        OptionalAddressRequest{.id = 1U, .width = 5U, .kind = PeAddressKind::code},
        OptionalAddressRequest{.id = 2U, .width = 8U, .kind = PeAddressKind::data},
        OptionalAddressRequest{.id = 3U, .width = 5U, .kind = PeAddressKind::code},
        OptionalAddressRequest{.id = 4U, .width = 8U, .kind = PeAddressKind::writable_data},
        OptionalAddressRequest{.id = 5U, .width = 8U, .kind = PeAddressKind::data},
    };
    const auto resolve_vm = [&] noexcept {
        return resolve_optional_addresses(vm_opt_mappings,
            vm_sections,
            0x4000U,
            vm_opt_requests,
            os_optional_memory);
    };

    check(resolve_vm().available == std::array{true, true, true, true, true},
        "all optional LED bindings resolve when OS pages match required protections");

    REQUIRE(guard.protect({.offset = 0x1000U, .size = 0x1000U}, PAGE_NOACCESS));
    const auto vm_code_hidden = resolve_vm();
    check(!vm_code_hidden.available[0] && !vm_code_hidden.available[2] &&
              vm_code_hidden.available[1] && vm_code_hidden.available[3] &&
              vm_code_hidden.available[4],
        "optional code pointers fail resolution when their OS page is PAGE_NOACCESS");
    REQUIRE(guard.protect({.offset = 0x1000U, .size = 0x1000U}, PAGE_EXECUTE_READ));

    REQUIRE(guard.protect({.offset = 0x2000U, .size = 0x1000U}, PAGE_NOACCESS));
    const auto vm_data_hidden = resolve_vm();
    check(vm_data_hidden.available[0] && !vm_data_hidden.available[1] &&
              vm_data_hidden.available[2] && vm_data_hidden.available[3] &&
              !vm_data_hidden.available[4],
        "optional data singletons fail resolution when their OS page is PAGE_NOACCESS");
    REQUIRE(guard.protect({.offset = 0x2000U, .size = 0x1000U}, PAGE_READONLY));

    REQUIRE(guard.protect({.offset = 0x3000U, .size = 0x1000U}, PAGE_READONLY));
    const auto vm_slot_readonly = resolve_vm();
    check(vm_slot_readonly.available[0] && vm_slot_readonly.available[1] &&
              vm_slot_readonly.available[2] && !vm_slot_readonly.available[3] &&
              vm_slot_readonly.available[4],
        "writable radiation_source_slot rejects read-only OS pages even inside .data section");
    REQUIRE(guard.protect({.offset = 0x3000U, .size = 0x1000U}, PAGE_READWRITE));
    check(resolve_vm().available == std::array{true, true, true, true, true},
        "radiation_source_slot resolves again once OS page is PAGE_READWRITE");
}

TEST_CASE("fallout4.native_led.optional_id_map.og_v0_mappings_resolve_exact_rvas",
    "[unit][fallout4][native_led]") {
    const std::array<OptionalIdMapping, 7U> og_v0_mappings{
        OptionalIdMapping{.id = 1173627U, .offset = 0x243E0U},
        OptionalIdMapping{.id = 1569706U, .offset = 0x58CEE98U},
        OptionalIdMapping{.id = 1036693U, .offset = 0xF0F190U},
        OptionalIdMapping{.id = 696410U, .offset = 0x5A66008U},
        OptionalIdMapping{.id = 1424022U, .offset = 0x58CEC18U},
        OptionalIdMapping{.id = 1059021U, .offset = 0xAAC850U},
        OptionalIdMapping{.id = 769277U, .offset = 0x2F4C0U},
    };
    const std::array<ImageSectionRange, 3U> og_sections{
        ImageSectionRange{.rva = 0x1000U,
            .size = 0x2D00000U,
            .characteristics = image_section_read | image_section_execute},
        ImageSectionRange{.rva = 0x5800000U,
            .size = 0x400000U,
            .characteristics = image_section_read | image_section_write},
        ImageSectionRange{.rva = 0x2E00000U,
            .size = 0x800000U,
            .characteristics = image_section_read},
    };
    const std::array<OptionalAddressRequest, 7U> og_requests{
        OptionalAddressRequest{.id = 1173627U, .width = 5U, .kind = PeAddressKind::code},
        OptionalAddressRequest{.id = 1569706U, .width = 8U, .kind = PeAddressKind::data},
        OptionalAddressRequest{.id = 1036693U, .width = 5U, .kind = PeAddressKind::code},
        OptionalAddressRequest{.id = 696410U, .width = 8U, .kind = PeAddressKind::writable_data},
        OptionalAddressRequest{.id = 1424022U, .width = 8U, .kind = PeAddressKind::data},
        OptionalAddressRequest{.id = 1059021U,
            .width = og_radiation_factory_expected_size,
            .kind = PeAddressKind::code},
        OptionalAddressRequest{.id = 769277U,
            .width = radiation_register_sink_min_bytes,
            .kind = PeAddressKind::code},
    };
    const auto og_resolved = resolve_optional_addresses(og_v0_mappings,
        og_sections,
        0x6700000U,
        og_requests,
        allow_all_optional_memory());
    for (const bool available : og_resolved.available) {
        check(available, "OG optional ID resolves into expected section");
    }
    check(og_resolved.rvas[3] == 0x5A66008U && og_resolved.rvas[5] == 0xAAC850U &&
              og_resolved.rvas[6] == 0x2F4C0U,
        "OG optional address resolution recovers exact radiation slot, factory, and RegisterSink "
        "RVAs");
}
