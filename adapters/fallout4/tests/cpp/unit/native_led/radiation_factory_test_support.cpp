#include "radiation_factory_test_support.hpp"

#include "common/native/pe_image.hpp"
#include "native/radiation_factory.hpp"
#include "native/runtime_profile.hpp"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace fallout4_adapter::native::tests {
namespace {

using inputnext::adapters::native::image_section_execute;
using inputnext::adapters::native::image_section_read;
using inputnext::adapters::native::image_section_write;
using inputnext::adapters::native::ImageSectionRange;
using inputnext::adapters::native::PeAddressKind;
using inputnext::adapters::native::PeMemoryAccess;
using inputnext::adapters::native::PeRvaExtent;

inline constexpr std::size_t synthetic_radiation_image_size = 0xB00U;
inline constexpr std::uint32_t test_og_ctor_expected_size = 0xAAU;
inline constexpr std::uint32_t test_storage_initialized_offset = 0x60U;
inline constexpr std::string_view test_kill_sdm_sink_rtti{
    ".?AV?$BSTEventSink@UKillSDMEvent@BSTGlobalEvent@@@@"};
inline constexpr std::string_view test_event_source_rtti{
    ".?AV?$EventSource@UCurrentRadiationSourceCount@@@BSTGlobalEvent@@"};

struct TestCompleteObjectLocator {
    std::uint32_t signature{};
    std::uint32_t offset{};
    std::uint32_t cd_offset{};
    std::uint32_t type_descriptor_rva{};
    std::uint32_t hierarchy_descriptor_rva{};
    std::uint32_t self_rva{};
};

struct CodeChunk {
    std::size_t offset{};
    std::span<const std::uint8_t> bytes;
};

enum class RipTargetSlot : std::uint8_t {
    slot,
    storage,
    storage_initialized,
    intermediate_vtable,
    final_vtable,
    register_sink,
    og_ctor,
};

struct RipFixupSpec {
    std::size_t disp_offset{};
    std::uint32_t next_ip_offset{};
    RipTargetSlot target{};
};

template <class T>
void write_le(std::span<std::byte> buffer, std::size_t offset, T value) {
    REQUIRE(offset + sizeof(T) <= buffer.size());
    std::memcpy(buffer.data() + offset, &value, sizeof(T));
}

[[nodiscard]] std::uint32_t resolve_rip_target(const RadiationImageLayout& layout,
    RipTargetSlot target) noexcept {
    switch (target) {
    case RipTargetSlot::slot:
        return layout.slot_rva;
    case RipTargetSlot::storage:
        return layout.storage_rva;
    case RipTargetSlot::storage_initialized:
        return layout.storage_rva + test_storage_initialized_offset;
    case RipTargetSlot::intermediate_vtable:
        return layout.intermediate_vtable_rva;
    case RipTargetSlot::final_vtable:
        return layout.final_vtable_rva;
    case RipTargetSlot::register_sink:
        return layout.register_rva;
    case RipTargetSlot::og_ctor:
        return layout.ctor_rva;
    }
    return 0U;
}

void apply_code_chunks(std::span<std::byte> code, std::span<const CodeChunk> chunks) {
    for (const auto& chunk : chunks) {
        REQUIRE(chunk.offset + chunk.bytes.size() <= code.size());
        std::memcpy(code.data() + chunk.offset, chunk.bytes.data(), chunk.bytes.size());
    }
}

void apply_rip_fixups(std::span<std::byte> code,
    std::uint32_t base_rva,
    const RadiationImageLayout& layout,
    std::span<const RipFixupSpec> fixups) {
    for (const auto& fixup : fixups) {
        write_disp32(code,
            {.disp_offset = fixup.disp_offset,
                .base_rva = base_rva,
                .next_ip_offset = fixup.next_ip_offset,
                .target_rva = resolve_rip_target(layout, fixup.target)});
    }
}

void write_register_sink_stub(std::span<std::byte> image, std::uint32_t register_rva) {
    static constexpr std::array<std::uint8_t, 5U> entry{0x48, 0x85, 0xD2, 0x74, 0x05};
    REQUIRE(register_rva + entry.size() <= image.size());
    std::memcpy(image.data() + register_rva, entry.data(), entry.size());
}

void emit_ae_radiation_code(std::span<std::byte> image, const RadiationImageLayout& layout) {
    static constexpr std::array<std::uint8_t, 7U>
        prologue{0x48, 0x83, 0xEC, 0x28, 0x48, 0x83, 0x3D};
    static constexpr std::array<std::uint8_t, 7U> jne_op{0x00, 0x0F, 0x85, 0xB0, 0x00, 0x00, 0x00};
    static constexpr std::array<std::uint8_t, 3U> lea_rax{0x48, 0x8D, 0x05};
    static constexpr std::array<std::uint8_t, 3U> mov_kill{0x48, 0x8B, 0x19};
    static constexpr std::array<std::uint8_t, 3U> mov_rax{0x48, 0x89, 0x05};
    static constexpr std::array<std::uint8_t, 3U> lea_rdi{0x48, 0x8D, 0x3D};
    static constexpr std::array<std::uint8_t, 3U> mov_slot{0x48, 0x89, 0x3D};
    static constexpr std::array<std::uint8_t, 2U> clear_notifying{0xC6, 0x05};
    static constexpr std::array<std::uint8_t, 1U> zero_byte{0x00};
    static constexpr std::array<std::uint8_t, 1U> call_opcode{0xE8};
    static constexpr std::array<std::uint8_t, 5U> epilogue{0x48, 0x83, 0xC4, 0x28, 0xC3};

    const std::array<CodeChunk, 14U> chunks{
        CodeChunk{.offset = 0x00U, .bytes = prologue},
        CodeChunk{.offset = 0x0BU, .bytes = jne_op},
        CodeChunk{.offset = 0x12U, .bytes = lea_rax},
        CodeChunk{.offset = 0x1EU, .bytes = mov_kill},
        CodeChunk{.offset = 0x28U, .bytes = mov_rax},
        CodeChunk{.offset = 0x3CU, .bytes = lea_rdi},
        CodeChunk{.offset = 0x43U, .bytes = mov_slot},
        CodeChunk{.offset = 0x91U, .bytes = lea_rax},
        CodeChunk{.offset = 0x98U, .bytes = clear_notifying},
        CodeChunk{.offset = 0x9EU, .bytes = zero_byte},
        CodeChunk{.offset = 0xA2U, .bytes = mov_rax},
        CodeChunk{.offset = 0xACU, .bytes = call_opcode},
        CodeChunk{.offset = 0xB6U, .bytes = mov_slot},
        CodeChunk{.offset = 0xC2U, .bytes = epilogue},
    };
    const std::array<RipFixupSpec, 10U> fixups{
        RipFixupSpec{.disp_offset = 0x07U, .next_ip_offset = 0x0CU, .target = RipTargetSlot::slot},
        RipFixupSpec{.disp_offset = 0x15U,
            .next_ip_offset = 0x19U,
            .target = RipTargetSlot::intermediate_vtable},
        RipFixupSpec{.disp_offset = 0x2BU,
            .next_ip_offset = 0x2FU,
            .target = RipTargetSlot::storage},
        RipFixupSpec{.disp_offset = 0x3FU,
            .next_ip_offset = 0x43U,
            .target = RipTargetSlot::storage},
        RipFixupSpec{.disp_offset = 0x46U, .next_ip_offset = 0x4AU, .target = RipTargetSlot::slot},
        RipFixupSpec{.disp_offset = 0x94U,
            .next_ip_offset = 0x98U,
            .target = RipTargetSlot::final_vtable},
        RipFixupSpec{.disp_offset = 0x9AU,
            .next_ip_offset = 0x9FU,
            .target = RipTargetSlot::storage_initialized},
        RipFixupSpec{.disp_offset = 0xA5U,
            .next_ip_offset = 0xA9U,
            .target = RipTargetSlot::storage},
        RipFixupSpec{.disp_offset = 0xADU,
            .next_ip_offset = 0xB1U,
            .target = RipTargetSlot::register_sink},
        RipFixupSpec{.disp_offset = 0xB9U, .next_ip_offset = 0xBDU, .target = RipTargetSlot::slot},
    };

    const auto code = image.subspan(layout.factory_rva, ae_radiation_factory_expected_size);
    std::ranges::fill(code, std::byte{0x90});
    apply_code_chunks(code, chunks);
    apply_rip_fixups(code, layout.factory_rva, layout, fixups);
}

void emit_og_radiation_code(std::span<std::byte> image, const RadiationImageLayout& layout) {
    static constexpr std::array<std::uint8_t, 7U>
        factory_prologue{0x48, 0x83, 0xEC, 0x28, 0x48, 0x83, 0x3D};
    static constexpr std::array<std::uint8_t, 9U>
        factory_body{0x00, 0x75, 0x16, 0x48, 0x8B, 0xD1, 0x48, 0x8D, 0x0D};
    static constexpr std::array<std::uint8_t, 1U> call_opcode{0xE8};
    static constexpr std::array<std::uint8_t, 3U> factory_store{0x48, 0x89, 0x05};
    static constexpr std::array<std::uint8_t, 5U> factory_epilogue{0x48, 0x83, 0xC4, 0x28, 0xC3};

    const std::array<CodeChunk, 5U> factory_chunks{
        CodeChunk{.offset = 0x00U, .bytes = factory_prologue},
        CodeChunk{.offset = 0x0BU, .bytes = factory_body},
        CodeChunk{.offset = 0x18U, .bytes = call_opcode},
        CodeChunk{.offset = 0x1DU, .bytes = factory_store},
        CodeChunk{.offset = 0x24U, .bytes = factory_epilogue},
    };
    const std::array<RipFixupSpec, 4U> factory_fixups{
        RipFixupSpec{.disp_offset = 0x07U, .next_ip_offset = 0x0CU, .target = RipTargetSlot::slot},
        RipFixupSpec{.disp_offset = 0x14U,
            .next_ip_offset = 0x18U,
            .target = RipTargetSlot::storage},
        RipFixupSpec{.disp_offset = 0x19U,
            .next_ip_offset = 0x1DU,
            .target = RipTargetSlot::og_ctor},
        RipFixupSpec{.disp_offset = 0x20U, .next_ip_offset = 0x24U, .target = RipTargetSlot::slot},
    };

    const auto factory = image.subspan(layout.factory_rva, og_radiation_factory_expected_size);
    apply_code_chunks(factory, factory_chunks);
    apply_rip_fixups(factory, layout.factory_rva, layout, factory_fixups);

    static constexpr std::array<std::uint8_t, 0x27U> ctor_prologue{
        0x48,
        0x89,
        0x5C,
        0x24,
        0x08,
        0x48,
        0x89,
        0x74,
        0x24,
        0x10,
        0x57,
        0x48,
        0x83,
        0xEC,
        0x20,
        0x48,
        0x8D,
        0x41,
        0x08,
        0x48,
        0x8B,
        0xF9,
        0x33,
        0xC9,
        0x48,
        0x8B,
        0xF2,
        0x48,
        0x85,
        0xC0,
        0x74,
        0x0D,
        0x48,
        0x83,
        0xC0,
        0xF8,
        0x48,
        0x89,
        0x05,
    };
    static constexpr std::array<std::uint8_t, 5U> ctor_null_branch{0xEB, 0x07, 0x48, 0x89, 0x0D};
    static constexpr std::array<std::uint8_t, 3U> lea_rax{0x48, 0x8D, 0x05};
    static constexpr std::array<std::uint8_t, 3U> mov_rdi_rax{0x48, 0x89, 0x07};
    static constexpr std::array<std::uint8_t, 0x0EU> post_vtable_setup{
        0xC6,
        0x47,
        0x60,
        0x00,
        0x48,
        0x8B,
        0xD7,
        0x48,
        0x8B,
        0xCE,
        0x48,
        0x89,
        0x07,
        0xE8,
    };
    static constexpr std::array<std::uint8_t, 0x13U> ctor_epilogue{
        0x48,
        0x8B,
        0x5C,
        0x24,
        0x30,
        0x48,
        0x8B,
        0x74,
        0x24,
        0x38,
        0x48,
        0x8B,
        0xC7,
        0x48,
        0x83,
        0xC4,
        0x20,
        0x5F,
        0xC3,
    };

    const std::array<CodeChunk, 7U> ctor_chunks{
        CodeChunk{.offset = 0x00U, .bytes = ctor_prologue},
        CodeChunk{.offset = 0x2BU, .bytes = ctor_null_branch},
        CodeChunk{.offset = 0x34U, .bytes = lea_rax},
        CodeChunk{.offset = 0x3BU, .bytes = mov_rdi_rax},
        CodeChunk{.offset = 0x7EU, .bytes = lea_rax},
        CodeChunk{.offset = 0x85U, .bytes = post_vtable_setup},
        CodeChunk{.offset = 0x97U, .bytes = ctor_epilogue},
    };
    const std::array<RipFixupSpec, 5U> ctor_fixups{
        RipFixupSpec{.disp_offset = 0x27U, .next_ip_offset = 0x2BU, .target = RipTargetSlot::slot},
        RipFixupSpec{.disp_offset = 0x30U, .next_ip_offset = 0x34U, .target = RipTargetSlot::slot},
        RipFixupSpec{.disp_offset = 0x37U,
            .next_ip_offset = 0x3BU,
            .target = RipTargetSlot::intermediate_vtable},
        RipFixupSpec{.disp_offset = 0x81U,
            .next_ip_offset = 0x85U,
            .target = RipTargetSlot::final_vtable},
        RipFixupSpec{.disp_offset = 0x93U,
            .next_ip_offset = 0x97U,
            .target = RipTargetSlot::register_sink},
    };

    const auto ctor = image.subspan(layout.ctor_rva, test_og_ctor_expected_size);
    std::ranges::fill(ctor, std::byte{0x90});
    apply_code_chunks(ctor, ctor_chunks);
    apply_rip_fixups(ctor, layout.ctor_rva, layout, ctor_fixups);
}

void write_common_radiation_metadata(std::span<std::byte> image,
    const RadiationImageLayout& layout) {
    write_rtti_vtable(image,
        {.vtable_rva = layout.intermediate_vtable_rva,
            .col_rva = layout.intermediate_col_rva,
            .td_rva = layout.intermediate_td_rva,
            .vfn_rva = layout.vfn_rva,
            .rtti_name = test_kill_sdm_sink_rtti});
    write_rtti_vtable(image,
        {.vtable_rva = layout.final_vtable_rva,
            .col_rva = layout.final_col_rva,
            .td_rva = layout.final_td_rva,
            .vfn_rva = layout.vfn_rva,
            .rtti_name = test_event_source_rtti});
    write_register_sink_stub(image, layout.register_rva);
}

} // namespace

void check(bool condition, const char* message) {
    INFO(message);
    CHECK(condition);
}

void write_disp32(std::span<std::byte> code, const RipSlotFixup& fixup) {
    const auto disp = static_cast<std::int32_t>(
        static_cast<std::int64_t>(fixup.target_rva) -
        (static_cast<std::int64_t>(fixup.base_rva) + fixup.next_ip_offset));
    write_le<std::int32_t>(code, fixup.disp_offset, disp);
}

bool test_rip_target_equals(std::span<const std::byte> code,
    TestRipDisplacementSite site,
    std::uint32_t expected_rva) noexcept {
    if (site.disp_offset + sizeof(std::int32_t) > code.size()) {
        return false;
    }
    std::int32_t disp{};
    std::memcpy(&disp, code.data() + site.disp_offset, sizeof(disp));
    return static_cast<std::int64_t>(site.next_ip_offset) + disp ==
           static_cast<std::int64_t>(expected_rva);
}

std::array<ImageSectionRange, 3> radiation_test_sections() noexcept {
    return {
        ImageSectionRange{.rva = 0x100U,
            .size = 0x300U,
            .characteristics = image_section_read | image_section_execute},
        ImageSectionRange{.rva = 0x400U,
            .size = 0x300U,
            .characteristics = image_section_read | image_section_write},
        ImageSectionRange{.rva = 0x700U, .size = 0x300U, .characteristics = image_section_read},
    };
}

std::array<ImageSectionRange, 3> radiation_vm_sections() noexcept {
    return {
        ImageSectionRange{.rva = 0x100U,
            .size = 0x1300U,
            .characteristics = image_section_read | image_section_execute},
        ImageSectionRange{.rva = 0x2000U, .size = 0x500U, .characteristics = image_section_read},
        ImageSectionRange{.rva = 0x3000U,
            .size = 0x500U,
            .characteristics = image_section_read | image_section_write},
    };
}

RadiationImageLayout make_vm_radiation_layout(GameRuntime runtime) noexcept {
    return RadiationImageLayout{
        .factory_rva = 0x100U,
        .ctor_rva = runtime == GameRuntime::og_1_10_163 ? 0x1000U : 0x180U,
        .register_rva = runtime == GameRuntime::og_1_10_163 ? 0x240U : 0x1000U,
        .vfn_rva = 0x2C0U,
        .slot_rva = 0x3010U,
        .storage_rva = 0x3080U,
        .intermediate_td_rva = 0x3120U,
        .final_td_rva = 0x3180U,
        .intermediate_vtable_rva = 0x2008U,
        .final_vtable_rva = 0x2088U,
        .intermediate_col_rva = 0x2100U,
        .final_col_rva = 0x2140U,
    };
}

RadiationFactoryBinding make_factory_binding(const RadiationImageLayout& layout) noexcept {
    return RadiationFactoryBinding{
        .factory_rva = layout.factory_rva,
        .source_slot_rva = layout.slot_rva,
        .register_sink_rva = layout.register_rva,
    };
}

std::optional<RadiationFactoryTargets> inspect_synthetic_radiation_factory(
    const std::span<const std::byte>& image_bytes,
    std::span<const ImageSectionRange> sections,
    RadiationFactoryBinding binding,
    GameRuntime runtime) noexcept {
    const PeMemoryAccess access{
        .accessible =
            [](const void* context, PeRvaExtent extent, PeAddressKind /*kind*/) noexcept {
                const auto* span = static_cast<const std::span<const std::byte>*>(context);
                return span != nullptr && extent.size != 0U && extent.rva <= span->size() &&
                       extent.size <= span->size() - extent.rva;
            },
        .context = std::addressof(image_bytes),
    };
    return inspect_radiation_source_factory(image_bytes, sections, binding, runtime, access);
}

bool valid_synthetic_radiation_factory(const std::span<const std::byte>& image_bytes,
    std::span<const ImageSectionRange> sections,
    RadiationFactoryBinding binding,
    GameRuntime runtime) noexcept {
    return inspect_synthetic_radiation_factory(image_bytes, sections, binding, runtime).has_value();
}

void write_rtti_vtable(std::span<std::byte> image, const RttiVtableFixtureSpec& spec) {
    const auto base = reinterpret_cast<std::uintptr_t>(image.data());
    write_le<std::uintptr_t>(image, spec.vtable_rva - sizeof(std::uintptr_t), base + spec.col_rva);
    write_le<std::uintptr_t>(image, spec.vtable_rva, base + spec.vfn_rva);
    write_le<std::uintptr_t>(image, spec.vtable_rva + sizeof(std::uintptr_t), base + spec.vfn_rva);

    const TestCompleteObjectLocator col{
        .signature = 1U,
        .offset = 0U,
        .cd_offset = 0U,
        .type_descriptor_rva = spec.td_rva,
        .hierarchy_descriptor_rva = 0U,
        .self_rva = spec.col_rva,
    };
    write_le(image, spec.col_rva, col);

    const std::size_t name_offset = spec.td_rva + 16U;
    REQUIRE(name_offset + spec.rtti_name.size() + 1U <= image.size());
    std::memcpy(image.data() + name_offset, spec.rtti_name.data(), spec.rtti_name.size());
    image[name_offset + spec.rtti_name.size()] = std::byte{0};
}

void write_radiation_image(GameRuntime runtime,
    std::span<std::byte> image,
    const RadiationImageLayout& layout) {
    if (runtime == GameRuntime::ae_1_11_240) {
        emit_ae_radiation_code(image, layout);
    } else {
        emit_og_radiation_code(image, layout);
    }
    write_common_radiation_metadata(image, layout);
}

std::vector<std::byte> build_radiation_image(GameRuntime runtime,
    const RadiationImageLayout& layout) {
    std::vector<std::byte> image(synthetic_radiation_image_size, std::byte{0xCC});
    write_radiation_image(runtime, image, layout);
    return image;
}

} // namespace fallout4_adapter::native::tests
