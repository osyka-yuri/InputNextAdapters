#include "native/radiation_factory.hpp"
#include "native/runtime_profile.hpp"
#include "radiation_factory_fixtures.hpp"
#include "radiation_factory_test_support.hpp"

#include <catch2/catch_test_macros.hpp>

// Include after Catch2 headers because these pull <Windows.h>.
#include "common/native/module_memory.hpp"
#include "common/native/pe_image.hpp"
#include "common/tests/native/virtual_allocation.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>

namespace {

using namespace fallout4_adapter::native;
using namespace fallout4_adapter::native::tests;
using inputnext::adapters::native::pe_span_memory_accessible;
using inputnext::adapters::native::PeMemoryAccess;
using inputnext::adapters::native::testing::ScopedVirtualAllocation;

void write_rel32_detour(std::span<std::byte> image, std::uint32_t target_rva) {
    constexpr std::array<std::byte, 5U> detour{
        std::byte{0xE9},
        std::byte{0x00},
        std::byte{0x00},
        std::byte{0x00},
        std::byte{0x00},
    };
    REQUIRE(target_rva + detour.size() <= image.size());
    std::memcpy(image.data() + target_rva, detour.data(), detour.size());
}

void write_unrelated_final_event_source_rtti(std::span<std::byte> image,
    const RadiationImageLayout& layout) {
    write_rtti_vtable(image,
        {.vtable_rva = layout.final_vtable_rva,
            .col_rva = layout.final_col_rva,
            .td_rva = layout.final_td_rva,
            .vfn_rva = layout.vfn_rva,
            .rtti_name = ".?AV?$EventSource@UOtherGlobalEvent@@@BSTGlobalEvent@@"});
}

} // namespace

TEST_CASE("fallout4.native_led.radiation_factory.verbatim_machine_code_targets",
    "[unit][fallout4][native_led]") {
    check(test_rip_target_equals(std::as_bytes(std::span{fixtures::raw_ae_1_11_240_0_factory}),
              {.disp_offset = 0x3FU, .next_ip_offset = 0x43U},
              0x3279580U - 0x1055230U) &&
              test_rip_target_equals(std::as_bytes(std::span{fixtures::raw_ae_1_11_240_0_factory}),
                  {.disp_offset = 0x07U, .next_ip_offset = 0x0CU},
                  0x3279570U - 0x1055230U),
        "verbatim Fallout4.exe 1.11.240.0 machine code targets slot 0x3279570 and storage "
        "0x3279580");

    check(test_rip_target_equals(std::as_bytes(std::span{fixtures::raw_og_1_10_163_0_factory}),
              {.disp_offset = 0x14U, .next_ip_offset = 0x18U},
              0x5A66080U - 0xAAC850U) &&
              test_rip_target_equals(std::as_bytes(std::span{fixtures::raw_og_1_10_163_0_factory}),
                  {.disp_offset = 0x19U, .next_ip_offset = 0x1DU},
                  0xAAD3F0U - 0xAAC850U),
        "verbatim Fallout4.exe 1.10.163.0 factory targets storage 0x5A66080 and ctor 0xAAD3F0");
}

TEST_CASE("fallout4.native_led.radiation_factory.ae_validation_and_invariants",
    "[unit][fallout4][native_led]") {
    const auto sections = radiation_test_sections();
    constexpr RadiationImageLayout layout{};
    const auto binding = make_factory_binding(layout);

    const auto valid_ae = build_radiation_image(GameRuntime::ae_1_11_240, layout);
    const auto targets =
        inspect_synthetic_radiation_factory(valid_ae, sections, binding, GameRuntime::ae_1_11_240);
    check(targets.has_value() && targets->storage_rva == layout.storage_rva &&
              targets->target_code_rva == layout.register_rva &&
              targets->register_sink_rva == layout.register_rva &&
              targets->final_vtable_rva == layout.final_vtable_rva,
        "verified 1.11.240.0 radiation factory prologue, storage, EventSource RTTI, and "
        "RegisterSink reachability pass");

    check(!valid_synthetic_radiation_factory(valid_ae, sections, binding, GameRuntime::og_1_10_163),
        "AE radiation factory image is rejected under OG validation");

    check(!valid_synthetic_radiation_factory(valid_ae,
              sections,
              RadiationFactoryBinding{.factory_rva = layout.factory_rva,
                  .source_slot_rva = layout.slot_rva + 8U,
                  .register_sink_rva = layout.register_rva},
              GameRuntime::ae_1_11_240),
        "AE radiation factory rejects a mismatched slot binding");

    check(!valid_synthetic_radiation_factory(valid_ae,
              sections,
              RadiationFactoryBinding{.factory_rva = layout.factory_rva,
                  .source_slot_rva = layout.slot_rva,
                  .register_sink_rva = layout.register_rva + 8U},
              GameRuntime::ae_1_11_240),
        "AE radiation factory rejects a mismatched RegisterSink Address Library binding");

    check(!valid_synthetic_radiation_factory(
              std::span<const std::byte>{valid_ae}.first(
                  layout.factory_rva + ae_radiation_factory_expected_size - 1U),
              sections,
              binding,
              GameRuntime::ae_1_11_240),
        "truncated AE factory image span is rejected");

    const auto bad_prologue = mutate_radiation_image(GameRuntime::ae_1_11_240,
        layout,
        [&](auto& image) { image[layout.factory_rva] = std::byte{0xCC}; });
    check(!valid_synthetic_radiation_factory(bad_prologue,
              sections,
              binding,
              GameRuntime::ae_1_11_240),
        "corrupted AE factory prologue fails validation");

    const auto wrong_cmp_slot =
        mutate_radiation_image(GameRuntime::ae_1_11_240, layout, [&](auto& image) {
            write_disp32(std::span{image}.subspan(layout.factory_rva),
                {.disp_offset = 0x07U,
                    .base_rva = layout.factory_rva,
                    .next_ip_offset = 0x0CU,
                    .target_rva = layout.slot_rva + 8U});
        });
    check(!valid_synthetic_radiation_factory(wrong_cmp_slot,
              sections,
              binding,
              GameRuntime::ae_1_11_240),
        "AE factory comparing a different slot global fails validation");

    const auto wrong_publish_slot =
        mutate_radiation_image(GameRuntime::ae_1_11_240, layout, [&](auto& image) {
            write_disp32(std::span{image}.subspan(layout.factory_rva),
                {.disp_offset = 0x46U,
                    .base_rva = layout.factory_rva,
                    .next_ip_offset = 0x4AU,
                    .target_rva = layout.slot_rva + 8U});
        });
    check(!valid_synthetic_radiation_factory(wrong_publish_slot,
              sections,
              binding,
              GameRuntime::ae_1_11_240),
        "AE factory publishing to a different slot global fails validation");

    const auto wrong_final_store =
        mutate_radiation_image(GameRuntime::ae_1_11_240, layout, [&](auto& image) {
            write_disp32(std::span{image}.subspan(layout.factory_rva),
                {.disp_offset = 0xB9U,
                    .base_rva = layout.factory_rva,
                    .next_ip_offset = 0xBDU,
                    .target_rva = layout.slot_rva + 8U});
        });
    check(!valid_synthetic_radiation_factory(wrong_final_store,
              sections,
              binding,
              GameRuntime::ae_1_11_240),
        "AE factory trailing store mismatch fails validation");

    const auto storage_alias =
        build_radiation_image(GameRuntime::ae_1_11_240, {.storage_rva = layout.slot_rva});
    check(!valid_synthetic_radiation_factory(storage_alias,
              sections,
              binding,
              GameRuntime::ae_1_11_240),
        "AE factory aliasing storage onto source slot is rejected");

    const auto ro_storage =
        build_radiation_image(GameRuntime::ae_1_11_240, {.storage_rva = 0x720U});
    check(
        !valid_synthetic_radiation_factory(ro_storage, sections, binding, GameRuntime::ae_1_11_240),
        "AE factory targeting read-only storage section is rejected");

    const auto data_register_call =
        build_radiation_image(GameRuntime::ae_1_11_240, {.register_rva = 0x460U});
    check(!valid_synthetic_radiation_factory(data_register_call,
              sections,
              RadiationFactoryBinding{.factory_rva = layout.factory_rva,
                  .source_slot_rva = layout.slot_rva,
                  .register_sink_rva = 0x460U},
              GameRuntime::ae_1_11_240),
        "AE factory calling non-executable registration target is rejected");

    const auto wrong_final_rtti = mutate_radiation_image(GameRuntime::ae_1_11_240,
        layout,
        [&](auto& image) { write_unrelated_final_event_source_rtti(image, layout); });
    check(!valid_synthetic_radiation_factory(wrong_final_rtti,
              sections,
              binding,
              GameRuntime::ae_1_11_240),
        "AE factory writing writable storage with unrelated EventSource RTTI is rejected");

    const auto hooked_register_sink = mutate_radiation_image(GameRuntime::ae_1_11_240,
        layout,
        [&](auto& image) { write_rel32_detour(image, layout.register_rva); });
    check(valid_synthetic_radiation_factory(hooked_register_sink,
              sections,
              binding,
              GameRuntime::ae_1_11_240),
        "AE factory permits third-party executable detour hooks at RegisterSink");

    const auto bad_notifying_clear =
        mutate_radiation_image(GameRuntime::ae_1_11_240, layout, [&](auto& image) {
            write_disp32(std::span{image}.subspan(layout.factory_rva),
                {.disp_offset = 0x9AU,
                    .base_rva = layout.factory_rva,
                    .next_ip_offset = 0x9FU,
                    .target_rva = layout.storage_rva + 0x58U});
        });
    check(!valid_synthetic_radiation_factory(bad_notifying_clear,
              sections,
              binding,
              GameRuntime::ae_1_11_240),
        "AE factory clearing unexpected notifying offset inside storage fails");
}

TEST_CASE("fallout4.native_led.radiation_factory.og_validation_and_ctor_invariants",
    "[unit][fallout4][native_led]") {
    const auto sections = radiation_test_sections();
    constexpr RadiationImageLayout layout{};
    const auto binding = make_factory_binding(layout);

    const auto valid_og = build_radiation_image(GameRuntime::og_1_10_163, layout);
    const auto targets =
        inspect_synthetic_radiation_factory(valid_og, sections, binding, GameRuntime::og_1_10_163);
    check(targets.has_value() && targets->storage_rva == layout.storage_rva &&
              targets->target_code_rva == layout.ctor_rva &&
              targets->register_sink_rva == layout.register_rva &&
              targets->final_vtable_rva == layout.final_vtable_rva,
        "verified 1.10.163.0 radiation factory, ctor, EventSource RTTI, RegisterSink, and static "
        "storage pass validation");

    check(!valid_synthetic_radiation_factory(valid_og, sections, binding, GameRuntime::ae_1_11_240),
        "OG radiation factory image is rejected under AE validation");

    check(!valid_synthetic_radiation_factory(valid_og,
              sections,
              RadiationFactoryBinding{.factory_rva = layout.factory_rva,
                  .source_slot_rva = layout.slot_rva + 8U,
                  .register_sink_rva = layout.register_rva},
              GameRuntime::og_1_10_163),
        "OG radiation factory rejects a mismatched slot binding");

    check(!valid_synthetic_radiation_factory(valid_og,
              sections,
              RadiationFactoryBinding{.factory_rva = layout.factory_rva,
                  .source_slot_rva = layout.slot_rva,
                  .register_sink_rva = layout.register_rva + 8U},
              GameRuntime::og_1_10_163),
        "OG radiation factory rejects a mismatched RegisterSink Address Library binding");

    const auto altered_abi = mutate_radiation_image(GameRuntime::og_1_10_163,
        layout,
        [&](auto& image) { image[layout.factory_rva + 0x10U] = std::byte{0x19U}; });
    check(!valid_synthetic_radiation_factory(altered_abi,
              sections,
              binding,
              GameRuntime::og_1_10_163),
        "OG radiation factory rejects altered argument-passing instruction");

    const auto storage_overlap =
        build_radiation_image(GameRuntime::og_1_10_163, {.storage_rva = layout.slot_rva - 0x60U});
    check(!valid_synthetic_radiation_factory(storage_overlap,
              sections,
              binding,
              GameRuntime::og_1_10_163),
        "OG radiation factory rejects static storage overlapping source slot");

    const auto unaligned_storage =
        build_radiation_image(GameRuntime::og_1_10_163, {.storage_rva = 0x484U});
    check(!valid_synthetic_radiation_factory(unaligned_storage,
              sections,
              binding,
              GameRuntime::og_1_10_163),
        "OG radiation factory rejects misaligned static storage");

    const auto ro_storage =
        build_radiation_image(GameRuntime::og_1_10_163, {.storage_rva = 0x720U});
    check(
        !valid_synthetic_radiation_factory(ro_storage, sections, binding, GameRuntime::og_1_10_163),
        "OG radiation factory rejects static storage outside writable data sections");

    const auto ctor_in_data = build_radiation_image(GameRuntime::og_1_10_163, {.ctor_rva = 0x490U});
    check(!valid_synthetic_radiation_factory(ctor_in_data,
              sections,
              binding,
              GameRuntime::og_1_10_163),
        "OG radiation factory rejects constructor outside readable executable sections");

    const auto bad_ctor_prologue = mutate_radiation_image(GameRuntime::og_1_10_163,
        layout,
        [&](auto& image) { image[layout.ctor_rva] = std::byte{0xCC}; });
    check(!valid_synthetic_radiation_factory(bad_ctor_prologue,
              sections,
              binding,
              GameRuntime::og_1_10_163),
        "OG radiation factory rejects altered constructor prologue");

    const auto ctor_wrong_slot =
        mutate_radiation_image(GameRuntime::og_1_10_163, layout, [&](auto& image) {
            write_disp32(std::span{image}.subspan(layout.ctor_rva),
                {.disp_offset = 0x27U,
                    .base_rva = layout.ctor_rva,
                    .next_ip_offset = 0x2BU,
                    .target_rva = layout.slot_rva + 8U});
        });
    check(!valid_synthetic_radiation_factory(ctor_wrong_slot,
              sections,
              binding,
              GameRuntime::og_1_10_163),
        "OG radiation factory rejects constructor publishing a different source slot");

    const auto ctor_wrong_null_slot =
        mutate_radiation_image(GameRuntime::og_1_10_163, layout, [&](auto& image) {
            write_disp32(std::span{image}.subspan(layout.ctor_rva),
                {.disp_offset = 0x30U,
                    .base_rva = layout.ctor_rva,
                    .next_ip_offset = 0x34U,
                    .target_rva = layout.slot_rva + 8U});
        });
    check(!valid_synthetic_radiation_factory(ctor_wrong_null_slot,
              sections,
              binding,
              GameRuntime::og_1_10_163),
        "OG radiation factory rejects constructor clearing a different slot on null");

    const auto ctor_bad_epilogue = mutate_radiation_image(GameRuntime::og_1_10_163,
        layout,
        [&](auto& image) { image[layout.ctor_rva + 0xA9U] = std::byte{0xCC}; });
    check(!valid_synthetic_radiation_factory(ctor_bad_epilogue,
              sections,
              binding,
              GameRuntime::og_1_10_163),
        "OG radiation factory rejects constructor lacking expected epilogue return");

    const auto wrong_final_rtti = mutate_radiation_image(GameRuntime::og_1_10_163,
        layout,
        [&](auto& image) { write_unrelated_final_event_source_rtti(image, layout); });
    check(!valid_synthetic_radiation_factory(wrong_final_rtti,
              sections,
              binding,
              GameRuntime::og_1_10_163),
        "OG constructor writing unrelated EventSource RTTI is rejected");

    const auto hooked_register_sink = mutate_radiation_image(GameRuntime::og_1_10_163,
        layout,
        [&](auto& image) { write_rel32_detour(image, layout.register_rva); });
    check(valid_synthetic_radiation_factory(hooked_register_sink,
              sections,
              binding,
              GameRuntime::og_1_10_163),
        "OG constructor permits third-party executable detour hooks at RegisterSink");

    const auto data_register_sink =
        build_radiation_image(GameRuntime::og_1_10_163, {.register_rva = 0x460U});
    check(!valid_synthetic_radiation_factory(data_register_sink,
              sections,
              RadiationFactoryBinding{.factory_rva = layout.factory_rva,
                  .source_slot_rva = layout.slot_rva,
                  .register_sink_rva = 0x460U},
              GameRuntime::og_1_10_163),
        "OG constructor calling non-executable RegisterSink target fails validation");
}

TEST_CASE("fallout4.native_led.radiation_factory.vm_page_protection_ordering",
    "[unit][fallout4][native_led]") {
    const ScopedVirtualAllocation guard{0x4000U, PAGE_EXECUTE_READWRITE};
    REQUIRE(guard.data() != nullptr);

    const auto vm_sections = radiation_vm_sections();
    const std::span<const std::byte> vm_image = guard.span();
    const PeMemoryAccess os_memory{
        .accessible = &pe_span_memory_accessible,
        .context = std::addressof(vm_image),
    };

    const auto vm_og_layout = make_vm_radiation_layout(GameRuntime::og_1_10_163);
    std::ranges::fill(guard.span(), std::byte{0xCC});
    write_radiation_image(GameRuntime::og_1_10_163, guard.span(), vm_og_layout);
    REQUIRE(guard.protect({.offset = 0x1000U, .size = 0x1000U}, PAGE_NOACCESS));
    check(!inspect_radiation_source_factory(vm_image,
              vm_sections,
              make_factory_binding(vm_og_layout),
              GameRuntime::og_1_10_163,
              os_memory)
              .has_value(),
        "OG validator checks OS page protection BEFORE reading ctor bytes on PAGE_NOACCESS");
    REQUIRE(guard.protect({.offset = 0x1000U, .size = 0x1000U}, PAGE_EXECUTE_READ));
    check(inspect_radiation_source_factory(vm_image,
              vm_sections,
              make_factory_binding(vm_og_layout),
              GameRuntime::og_1_10_163,
              os_memory)
              .has_value(),
        "OG validator succeeds once ctor page is committed and readable-executable");

    const auto vm_ae_layout = make_vm_radiation_layout(GameRuntime::ae_1_11_240);
    REQUIRE(guard.protect({.offset = 0x1000U, .size = 0x1000U}, PAGE_EXECUTE_READWRITE));
    std::ranges::fill(guard.span(), std::byte{0xCC});
    write_radiation_image(GameRuntime::ae_1_11_240, guard.span(), vm_ae_layout);
    REQUIRE(guard.protect({.offset = 0x1000U, .size = 0x1000U}, PAGE_NOACCESS));
    check(!inspect_radiation_source_factory(vm_image,
              vm_sections,
              make_factory_binding(vm_ae_layout),
              GameRuntime::ae_1_11_240,
              os_memory)
              .has_value(),
        "AE validator checks OS page protection BEFORE reading RegisterSink on PAGE_NOACCESS");
    REQUIRE(guard.protect({.offset = 0x1000U, .size = 0x1000U}, PAGE_EXECUTE_READ));
    REQUIRE(guard.protect({.offset = 0x2000U, .size = 0x1000U}, PAGE_NOACCESS));
    check(!inspect_radiation_source_factory(vm_image,
              vm_sections,
              make_factory_binding(vm_ae_layout),
              GameRuntime::ae_1_11_240,
              os_memory)
              .has_value(),
        "AE validator checks OS page protection BEFORE reading vtable/COL on PAGE_NOACCESS");
    REQUIRE(guard.protect({.offset = 0x2000U, .size = 0x1000U}, PAGE_READONLY));
    check(inspect_radiation_source_factory(vm_image,
              vm_sections,
              make_factory_binding(vm_ae_layout),
              GameRuntime::ae_1_11_240,
              os_memory)
              .has_value(),
        "AE validator succeeds once RegisterSink and .rdata vtable/COL pages are accessible");
}
