#include "native/radiation_factory.hpp"

#include "common/native/pe_image.hpp"
#include "native/runtime_profile.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

namespace fallout4_adapter::native {
namespace {

inline constexpr std::uint32_t og_radiation_ctor_expected_size = 0xAAU;
inline constexpr std::uint32_t radiation_static_storage_size = 0x68U;
inline constexpr std::uint32_t radiation_static_storage_initialized_offset = 0x60U;

inline constexpr std::string_view radiation_event_source_rtti_name{
    ".?AV?$EventSource@UCurrentRadiationSourceCount@@@BSTGlobalEvent@@"};

struct RipDisplacementSite {
    std::uint32_t base_rva{};
    std::uint32_t disp_offset{};
    std::uint32_t next_ip_offset{};
};

struct RadiationStorageTarget {
    std::uint32_t source_slot_rva{};
    std::uint32_t storage_rva{};
};

struct MsvcCompleteObjectLocator {
    std::uint32_t signature{};
    std::uint32_t offset{};
    std::uint32_t cd_offset{};
    std::uint32_t type_descriptor_rva{};
    std::uint32_t hierarchy_descriptor_rva{};
    std::uint32_t self_rva{};
};

static_assert(sizeof(MsvcCompleteObjectLocator) == 24U);

[[nodiscard]] bool can_access_extent(std::span<const std::byte> image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    const inputnext::adapters::native::PeMemoryAccess& memory,
    inputnext::adapters::native::PeRvaExtent extent,
    inputnext::adapters::native::PeAddressKind kind) noexcept {
    return image_bytes.size() <= UINT32_MAX && extent.size != 0U &&
           extent.rva <= image_bytes.size() && extent.size <= image_bytes.size() - extent.rva &&
           inputnext::adapters::native::section_contains_rva(sections,
               static_cast<std::uint32_t>(image_bytes.size()),
               extent.rva,
               extent.size,
               kind) &&
           memory.accessible(memory.context, extent, kind);
}

[[nodiscard]] bool bytes_equal_at(std::span<const std::byte> image_bytes,
    RipDisplacementSite site,
    std::span<const std::byte> expected) noexcept {
    if (site.disp_offset > image_bytes.size() ||
        site.base_rva > image_bytes.size() - site.disp_offset) {
        return false;
    }
    const auto start = static_cast<std::size_t>(site.base_rva) + site.disp_offset;
    if (expected.size() > image_bytes.size() - start) {
        return false;
    }
    return std::memcmp(image_bytes.data() + start, expected.data(), expected.size()) == 0;
}

[[nodiscard]] std::optional<std::uint32_t>
decode_rip_target_rva(std::span<const std::byte> image_bytes, RipDisplacementSite site) noexcept {
    if (site.disp_offset > image_bytes.size() ||
        site.base_rva > image_bytes.size() - site.disp_offset ||
        sizeof(std::int32_t) >
            image_bytes.size() - (static_cast<std::size_t>(site.base_rva) + site.disp_offset)) {
        return std::nullopt;
    }
    std::int32_t disp{};
    std::memcpy(&disp,
        image_bytes.data() + static_cast<std::size_t>(site.base_rva) + site.disp_offset,
        sizeof(disp));
    const auto target_rva = static_cast<std::int64_t>(site.base_rva) +
                            static_cast<std::int64_t>(site.next_ip_offset) + disp;
    if (target_rva < 0 || std::cmp_greater(target_rva, UINT32_MAX)) {
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(target_rva);
}

[[nodiscard]] bool rip_target_equals(std::span<const std::byte> image_bytes,
    RipDisplacementSite site,
    std::uint32_t expected_rva) noexcept {
    const auto target = decode_rip_target_rva(image_bytes, site);
    return target.has_value() && *target == expected_rva;
}

template <class Value>
requires std::is_trivially_copyable_v<Value>
[[nodiscard]] std::optional<Value> read_verified_value(std::span<const std::byte> image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    const inputnext::adapters::native::PeMemoryAccess& memory,
    std::uint32_t rva,
    inputnext::adapters::native::PeAddressKind kind) noexcept {
    constexpr std::size_t value_size = sizeof(Value);
    if (!std::in_range<std::uint32_t>(value_size)) {
        return std::nullopt;
    }
    if (!can_access_extent(image_bytes,
            sections,
            memory,
            {.rva = rva, .size = static_cast<std::uint32_t>(value_size)},
            kind)) {
        return std::nullopt;
    }
    Value value{};
    std::memcpy(&value, image_bytes.data() + rva, sizeof(Value));
    return value;
}

[[nodiscard]] std::optional<std::uint32_t> pointer_va_to_rva(std::span<const std::byte> image_bytes,
    std::uintptr_t target_va) noexcept {
    const auto image_base = reinterpret_cast<std::uintptr_t>(image_bytes.data());
    if (target_va < image_base) {
        return std::nullopt;
    }
    const auto delta = target_va - image_base;
    if (delta >= image_bytes.size() || delta > UINT32_MAX) {
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(delta);
}

[[nodiscard]] bool valid_radiation_storage_rva(std::span<const std::byte> image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    const inputnext::adapters::native::PeMemoryAccess& memory,
    RadiationStorageTarget target) noexcept {
    constexpr auto slot_width = static_cast<std::uint32_t>(sizeof(void*));
    const auto storage_end =
        static_cast<std::uint64_t>(target.storage_rva) + radiation_static_storage_size;
    const auto slot_end = static_cast<std::uint64_t>(target.source_slot_rva) + slot_width;
    const bool disjoint = storage_end <= target.source_slot_rva || slot_end <= target.storage_rva;
    return target.storage_rva != 0U && (target.storage_rva % alignof(void*)) == 0U && disjoint &&
           can_access_extent(image_bytes,
               sections,
               memory,
               {.rva = target.storage_rva, .size = radiation_static_storage_size},
               inputnext::adapters::native::PeAddressKind::writable_data);
}

struct CodeByteSlice {
    std::uint32_t offset{};
    std::span<const std::byte> bytes;
};

struct RipTargetExpectation {
    std::uint32_t disp_offset{};
    std::uint32_t next_ip_offset{};
    std::uint32_t target_rva{};
};

[[nodiscard]] bool all_code_slices_match(std::span<const std::byte> image_bytes,
    std::uint32_t base_rva,
    std::span<const CodeByteSlice> slices) noexcept {
    return std::ranges::all_of(slices, [&](const CodeByteSlice& slice) noexcept {
        return bytes_equal_at(image_bytes,
            {.base_rva = base_rva, .disp_offset = slice.offset},
            slice.bytes);
    });
}

[[nodiscard]] bool all_rip_targets_match(std::span<const std::byte> image_bytes,
    std::uint32_t base_rva,
    std::span<const RipTargetExpectation> expectations) noexcept {
    return std::ranges::all_of(expectations, [&](const RipTargetExpectation& expectation) noexcept {
        return rip_target_equals(image_bytes,
            {.base_rva = base_rva,
                .disp_offset = expectation.disp_offset,
                .next_ip_offset = expectation.next_ip_offset},
            expectation.target_rva);
    });
}

[[nodiscard]] bool can_access_factory_and_slot(std::span<const std::byte> image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    const inputnext::adapters::native::PeMemoryAccess& memory,
    RadiationFactoryBinding binding,
    std::uint32_t factory_expected_size) noexcept {
    return can_access_extent(image_bytes,
               sections,
               memory,
               {.rva = binding.factory_rva, .size = factory_expected_size},
               inputnext::adapters::native::PeAddressKind::code) &&
           can_access_extent(image_bytes,
               sections,
               memory,
               {.rva = binding.source_slot_rva,
                   .size = static_cast<std::uint32_t>(sizeof(std::uintptr_t))},
               inputnext::adapters::native::PeAddressKind::writable_data);
}

[[nodiscard]] bool valid_internal_vtable_fn(std::span<const std::byte> image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    const inputnext::adapters::native::PeMemoryAccess& memory,
    std::uintptr_t vfn_va) noexcept {
    // External vtable slot pointers (e.g. a third-party mod patching .rdata vtable entries into an
    // external DLL rather than using an inline detour in .text) are intentionally rejected here to
    // avoid calling unverified external pointers; only lazy source creation disables in that case.
    const auto vfn_rva = pointer_va_to_rva(image_bytes, vfn_va);
    return vfn_rva.has_value() && can_access_extent(image_bytes,
                                      sections,
                                      memory,
                                      {.rva = *vfn_rva, .size = 1U},
                                      inputnext::adapters::native::PeAddressKind::code);
}

[[nodiscard]] bool valid_vtable_slot_code(std::span<const std::byte> image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    const inputnext::adapters::native::PeMemoryAccess& memory,
    std::uint32_t vtable_rva) noexcept {
    if ((vtable_rva % alignof(std::uintptr_t)) != 0U) {
        return false;
    }
    const auto vfn_va = read_verified_value<std::uintptr_t>(image_bytes,
        sections,
        memory,
        vtable_rva,
        inputnext::adapters::native::PeAddressKind::data);
    return vfn_va.has_value() && valid_internal_vtable_fn(image_bytes, sections, memory, *vfn_va);
}

[[nodiscard]] bool valid_event_source_vtable_rtti(std::span<const std::byte> image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    const inputnext::adapters::native::PeMemoryAccess& memory,
    std::uint32_t vtable_rva) noexcept {
    constexpr auto ptr_size = static_cast<std::uint32_t>(sizeof(std::uintptr_t));
    constexpr std::uint32_t td_name_offset = 16U;
    if (vtable_rva < ptr_size || (vtable_rva % alignof(std::uintptr_t)) != 0U ||
        vtable_rva > UINT32_MAX - (2U * ptr_size) ||
        radiation_event_source_rtti_name.size() > UINT32_MAX - td_name_offset - 1U) {
        return false;
    }

    // Verify vtable[-1] (COL pointer) and vtable[0..1] slots before reading any bytes.
    if (!can_access_extent(image_bytes,
            sections,
            memory,
            {.rva = vtable_rva - ptr_size, .size = 3U * ptr_size},
            inputnext::adapters::native::PeAddressKind::data)) {
        return false;
    }

    std::uintptr_t col_va{};
    std::array<std::uintptr_t, 2U> vfn_vas{};
    std::memcpy(&col_va, image_bytes.data() + vtable_rva - ptr_size, ptr_size);
    std::memcpy(vfn_vas.data(), image_bytes.data() + vtable_rva, sizeof(vfn_vas));

    if (!std::ranges::all_of(vfn_vas, [&](std::uintptr_t vfn_va) noexcept {
            return valid_internal_vtable_fn(image_bytes, sections, memory, vfn_va);
        })) {
        return false;
    }

    const auto col_rva = pointer_va_to_rva(image_bytes, col_va);
    if (!col_rva || (*col_rva % alignof(std::uint32_t)) != 0U) {
        return false;
    }
    const auto col = read_verified_value<MsvcCompleteObjectLocator>(image_bytes,
        sections,
        memory,
        *col_rva,
        inputnext::adapters::native::PeAddressKind::data);
    if (!col || col->signature != 1U || col->offset != 0U || col->self_rva != *col_rva) {
        return false;
    }

    const auto td_rva = col->type_descriptor_rva;
    if ((td_rva % alignof(std::uintptr_t)) != 0U) {
        return false;
    }
    const auto td_total_size =
        static_cast<std::uint32_t>(td_name_offset + radiation_event_source_rtti_name.size() + 1U);
    if (!can_access_extent(image_bytes,
            sections,
            memory,
            {.rva = td_rva, .size = td_total_size},
            inputnext::adapters::native::PeAddressKind::data)) {
        return false;
    }

    const auto name_rva = td_rva + td_name_offset;
    const auto expected_bytes = std::as_bytes(std::span{radiation_event_source_rtti_name});
    return std::memcmp(image_bytes.data() + name_rva,
               expected_bytes.data(),
               expected_bytes.size()) == 0 &&
           image_bytes[name_rva + expected_bytes.size()] == std::byte{0};
}

[[nodiscard]] bool valid_register_sink_target(std::span<const std::byte> image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    const inputnext::adapters::native::PeMemoryAccess& memory,
    std::uint32_t register_rva) noexcept {
    return can_access_extent(image_bytes,
        sections,
        memory,
        {.rva = register_rva, .size = radiation_register_sink_min_bytes},
        inputnext::adapters::native::PeAddressKind::code);
}

[[nodiscard]] std::optional<RadiationFactoryTargets> inspect_ae_radiation_source_factory(
    std::span<const std::byte> image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    RadiationFactoryBinding binding,
    const inputnext::adapters::native::PeMemoryAccess& memory) noexcept {
    if (!can_access_factory_and_slot(image_bytes,
            sections,
            memory,
            binding,
            ae_radiation_factory_expected_size)) {
        return std::nullopt;
    }

    // Verified Fallout4.exe 1.11.240.0 ID 2248914 (RVA [0x1055230, 0x10552F7), 0xC7 bytes).
    constexpr std::array<std::byte, 7U> prologue{
        std::byte{0x48},
        std::byte{0x83},
        std::byte{0xEC},
        std::byte{0x28},
        std::byte{0x48},
        std::byte{0x83},
        std::byte{0x3D},
    };
    constexpr std::array<std::byte, 7U> jne_to_epilogue{
        std::byte{0x00},
        std::byte{0x0F},
        std::byte{0x85},
        std::byte{0xB0},
        std::byte{0x00},
        std::byte{0x00},
        std::byte{0x00},
    };
    constexpr std::array<std::byte, 3U> lea_rax_opcode{
        std::byte{0x48},
        std::byte{0x8D},
        std::byte{0x05},
    };
    constexpr std::array<std::byte, 3U> deref_kill_slot{
        std::byte{0x48},
        std::byte{0x8B},
        std::byte{0x19},
    };
    constexpr std::array<std::byte, 3U> mov_rax_opcode{
        std::byte{0x48},
        std::byte{0x89},
        std::byte{0x05},
    };
    constexpr std::array<std::byte, 3U> lea_rdi_opcode{
        std::byte{0x48},
        std::byte{0x8D},
        std::byte{0x3D},
    };
    constexpr std::array<std::byte, 3U> mov_slot_opcode{
        std::byte{0x48},
        std::byte{0x89},
        std::byte{0x3D},
    };
    constexpr std::array<std::byte, 2U> clear_notifying_opcode{
        std::byte{0xC6},
        std::byte{0x05},
    };
    constexpr std::array<std::byte, 1U> zero_imm{std::byte{0x00}};
    constexpr std::array<std::byte, 1U> call_opcode{std::byte{0xE8}};
    constexpr std::array<std::byte, 5U> epilogue{
        std::byte{0x48},
        std::byte{0x83},
        std::byte{0xC4},
        std::byte{0x28},
        std::byte{0xC3},
    };

    const std::array expected_slices{
        CodeByteSlice{.offset = 0x00U, .bytes = prologue},
        CodeByteSlice{.offset = 0x0BU, .bytes = jne_to_epilogue},
        CodeByteSlice{.offset = 0x12U, .bytes = lea_rax_opcode},
        CodeByteSlice{.offset = 0x1EU, .bytes = deref_kill_slot},
        CodeByteSlice{.offset = 0x28U, .bytes = mov_rax_opcode},
        CodeByteSlice{.offset = 0x3CU, .bytes = lea_rdi_opcode},
        CodeByteSlice{.offset = 0x43U, .bytes = mov_slot_opcode},
        CodeByteSlice{.offset = 0x91U, .bytes = lea_rax_opcode},
        CodeByteSlice{.offset = 0x98U, .bytes = clear_notifying_opcode},
        CodeByteSlice{.offset = 0x9EU, .bytes = zero_imm},
        CodeByteSlice{.offset = 0xA2U, .bytes = mov_rax_opcode},
        CodeByteSlice{.offset = 0xACU, .bytes = call_opcode},
        CodeByteSlice{.offset = 0xB6U, .bytes = mov_slot_opcode},
        CodeByteSlice{.offset = 0xC2U, .bytes = epilogue},
    };
    const std::array slot_checks{
        RipTargetExpectation{.disp_offset = 0x07U,
            .next_ip_offset = 0x0CU,
            .target_rva = binding.source_slot_rva},
        RipTargetExpectation{.disp_offset = 0x46U,
            .next_ip_offset = 0x4AU,
            .target_rva = binding.source_slot_rva},
        RipTargetExpectation{.disp_offset = 0xB9U,
            .next_ip_offset = 0xBDU,
            .target_rva = binding.source_slot_rva},
    };
    if (!all_code_slices_match(image_bytes, binding.factory_rva, expected_slices) ||
        !all_rip_targets_match(image_bytes, binding.factory_rva, slot_checks)) {
        return std::nullopt;
    }

    const auto storage_rva = decode_rip_target_rva(image_bytes,
        {.base_rva = binding.factory_rva, .disp_offset = 0x3FU, .next_ip_offset = 0x43U});
    const auto intermediate_vtable_rva = decode_rip_target_rva(image_bytes,
        {.base_rva = binding.factory_rva, .disp_offset = 0x15U, .next_ip_offset = 0x19U});
    const auto final_vtable_rva = decode_rip_target_rva(image_bytes,
        {.base_rva = binding.factory_rva, .disp_offset = 0x94U, .next_ip_offset = 0x98U});
    const auto register_rva = decode_rip_target_rva(image_bytes,
        {.base_rva = binding.factory_rva, .disp_offset = 0xADU, .next_ip_offset = 0xB1U});
    if (!storage_rva || !intermediate_vtable_rva || !final_vtable_rva || !register_rva ||
        *register_rva != binding.register_sink_rva ||
        *storage_rva > UINT32_MAX - radiation_static_storage_initialized_offset) {
        return std::nullopt;
    }

    const std::array storage_checks{
        RipTargetExpectation{.disp_offset = 0x2BU,
            .next_ip_offset = 0x2FU,
            .target_rva = *storage_rva},
        RipTargetExpectation{.disp_offset = 0x9AU,
            .next_ip_offset = 0x9FU,
            .target_rva = *storage_rva + radiation_static_storage_initialized_offset},
        RipTargetExpectation{.disp_offset = 0xA5U,
            .next_ip_offset = 0xA9U,
            .target_rva = *storage_rva},
    };
    if (!all_rip_targets_match(image_bytes, binding.factory_rva, storage_checks)) {
        return std::nullopt;
    }

    if (!valid_radiation_storage_rva(image_bytes,
            sections,
            memory,
            {.source_slot_rva = binding.source_slot_rva, .storage_rva = *storage_rva}) ||
        !valid_vtable_slot_code(image_bytes, sections, memory, *intermediate_vtable_rva) ||
        !valid_event_source_vtable_rtti(image_bytes, sections, memory, *final_vtable_rva) ||
        !valid_register_sink_target(image_bytes, sections, memory, *register_rva)) {
        return std::nullopt;
    }

    return RadiationFactoryTargets{
        .storage_rva = *storage_rva,
        .target_code_rva = *register_rva,
        .register_sink_rva = *register_rva,
        .final_vtable_rva = *final_vtable_rva,
    };
}

struct OgRadiationCtorTargets {
    std::uint32_t final_vtable_rva{};
    std::uint32_t register_sink_rva{};
};

struct OgRadiationCtorSite {
    std::uint32_t ctor_rva{};
    std::uint32_t source_slot_rva{};
    std::uint32_t register_sink_rva{};
};

[[nodiscard]] std::optional<OgRadiationCtorTargets> inspect_og_radiation_ctor(
    std::span<const std::byte> image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    OgRadiationCtorSite site,
    const inputnext::adapters::native::PeMemoryAccess& memory) noexcept {
    if (!can_access_extent(image_bytes,
            sections,
            memory,
            {.rva = site.ctor_rva, .size = og_radiation_ctor_expected_size},
            inputnext::adapters::native::PeAddressKind::code)) {
        return std::nullopt;
    }

    // Verified Fallout4.exe 1.10.163.0 EventSource<CurrentRadiationSourceCount> ctor [0xAAD3F0,
    // 0xAAD49A).
    constexpr std::array<std::byte, 0x27U> ctor_prologue{
        std::byte{0x48},
        std::byte{0x89},
        std::byte{0x5C},
        std::byte{0x24},
        std::byte{0x08},
        std::byte{0x48},
        std::byte{0x89},
        std::byte{0x74},
        std::byte{0x24},
        std::byte{0x10},
        std::byte{0x57},
        std::byte{0x48},
        std::byte{0x83},
        std::byte{0xEC},
        std::byte{0x20},
        std::byte{0x48},
        std::byte{0x8D},
        std::byte{0x41},
        std::byte{0x08},
        std::byte{0x48},
        std::byte{0x8B},
        std::byte{0xF9},
        std::byte{0x33},
        std::byte{0xC9},
        std::byte{0x48},
        std::byte{0x8B},
        std::byte{0xF2},
        std::byte{0x48},
        std::byte{0x85},
        std::byte{0xC0},
        std::byte{0x74},
        std::byte{0x0D},
        std::byte{0x48},
        std::byte{0x83},
        std::byte{0xC0},
        std::byte{0xF8},
        std::byte{0x48},
        std::byte{0x89},
        std::byte{0x05},
    };
    constexpr std::array<std::byte, 5U> ctor_null_branch{
        std::byte{0xEB},
        std::byte{0x07},
        std::byte{0x48},
        std::byte{0x89},
        std::byte{0x0D},
    };
    constexpr std::array<std::byte, 3U> lea_rax_opcode{
        std::byte{0x48},
        std::byte{0x8D},
        std::byte{0x05},
    };
    constexpr std::array<std::byte, 3U> mov_rdi_rax{
        std::byte{0x48},
        std::byte{0x89},
        std::byte{0x07},
    };
    constexpr std::array<std::byte, 0x0EU> post_vtable_register_setup{
        std::byte{0xC6},
        std::byte{0x47},
        std::byte{0x60},
        std::byte{0x00},
        std::byte{0x48},
        std::byte{0x8B},
        std::byte{0xD7},
        std::byte{0x48},
        std::byte{0x8B},
        std::byte{0xCE},
        std::byte{0x48},
        std::byte{0x89},
        std::byte{0x07},
        std::byte{0xE8},
    };
    constexpr std::array<std::byte, 0x13U> ctor_epilogue{
        std::byte{0x48},
        std::byte{0x8B},
        std::byte{0x5C},
        std::byte{0x24},
        std::byte{0x30},
        std::byte{0x48},
        std::byte{0x8B},
        std::byte{0x74},
        std::byte{0x24},
        std::byte{0x38},
        std::byte{0x48},
        std::byte{0x8B},
        std::byte{0xC7},
        std::byte{0x48},
        std::byte{0x83},
        std::byte{0xC4},
        std::byte{0x20},
        std::byte{0x5F},
        std::byte{0xC3},
    };

    const std::array expected_slices{
        CodeByteSlice{.offset = 0x00U, .bytes = ctor_prologue},
        CodeByteSlice{.offset = 0x2BU, .bytes = ctor_null_branch},
        CodeByteSlice{.offset = 0x34U, .bytes = lea_rax_opcode},
        CodeByteSlice{.offset = 0x3BU, .bytes = mov_rdi_rax},
        CodeByteSlice{.offset = 0x7EU, .bytes = lea_rax_opcode},
        CodeByteSlice{.offset = 0x85U, .bytes = post_vtable_register_setup},
        CodeByteSlice{.offset = 0x97U, .bytes = ctor_epilogue},
    };
    const std::array slot_checks{
        RipTargetExpectation{.disp_offset = 0x27U,
            .next_ip_offset = 0x2BU,
            .target_rva = site.source_slot_rva},
        RipTargetExpectation{.disp_offset = 0x30U,
            .next_ip_offset = 0x34U,
            .target_rva = site.source_slot_rva},
    };
    if (!all_code_slices_match(image_bytes, site.ctor_rva, expected_slices) ||
        !all_rip_targets_match(image_bytes, site.ctor_rva, slot_checks)) {
        return std::nullopt;
    }

    const auto intermediate_vtable_rva = decode_rip_target_rva(image_bytes,
        {.base_rva = site.ctor_rva, .disp_offset = 0x37U, .next_ip_offset = 0x3BU});
    const auto final_vtable_rva = decode_rip_target_rva(image_bytes,
        {.base_rva = site.ctor_rva, .disp_offset = 0x81U, .next_ip_offset = 0x85U});
    const auto register_sink_rva = decode_rip_target_rva(image_bytes,
        {.base_rva = site.ctor_rva, .disp_offset = 0x93U, .next_ip_offset = 0x97U});
    if (!intermediate_vtable_rva || !final_vtable_rva || !register_sink_rva ||
        *register_sink_rva != site.register_sink_rva ||
        !valid_vtable_slot_code(image_bytes, sections, memory, *intermediate_vtable_rva) ||
        !valid_event_source_vtable_rtti(image_bytes, sections, memory, *final_vtable_rva) ||
        !valid_register_sink_target(image_bytes, sections, memory, *register_sink_rva)) {
        return std::nullopt;
    }

    return OgRadiationCtorTargets{
        .final_vtable_rva = *final_vtable_rva,
        .register_sink_rva = *register_sink_rva,
    };
}

[[nodiscard]] std::optional<RadiationFactoryTargets> inspect_og_radiation_source_factory(
    std::span<const std::byte> image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    RadiationFactoryBinding binding,
    const inputnext::adapters::native::PeMemoryAccess& memory) noexcept {
    if (!can_access_factory_and_slot(image_bytes,
            sections,
            memory,
            binding,
            og_radiation_factory_expected_size)) {
        return std::nullopt;
    }

    // Verified Fallout4.exe 1.10.163.0 ID 1059021 (RVA [0xAAC850, 0xAAC879), 0x29 bytes).
    constexpr std::array<std::byte, 7U> prologue{
        std::byte{0x48},
        std::byte{0x83},
        std::byte{0xEC},
        std::byte{0x28},
        std::byte{0x48},
        std::byte{0x83},
        std::byte{0x3D},
    };
    constexpr std::array<std::byte, 9U> body_prefix{
        std::byte{0x00},
        std::byte{0x75},
        std::byte{0x16},
        std::byte{0x48},
        std::byte{0x8B},
        std::byte{0xD1},
        std::byte{0x48},
        std::byte{0x8D},
        std::byte{0x0D},
    };
    constexpr std::array<std::byte, 1U> call_opcode{std::byte{0xE8}};
    constexpr std::array<std::byte, 3U> mov_slot_opcode{
        std::byte{0x48},
        std::byte{0x89},
        std::byte{0x05},
    };
    constexpr std::array<std::byte, 5U> epilogue{
        std::byte{0x48},
        std::byte{0x83},
        std::byte{0xC4},
        std::byte{0x28},
        std::byte{0xC3},
    };

    const std::array expected_slices{
        CodeByteSlice{.offset = 0x00U, .bytes = prologue},
        CodeByteSlice{.offset = 0x0BU, .bytes = body_prefix},
        CodeByteSlice{.offset = 0x18U, .bytes = call_opcode},
        CodeByteSlice{.offset = 0x1DU, .bytes = mov_slot_opcode},
        CodeByteSlice{.offset = 0x24U, .bytes = epilogue},
    };
    const std::array slot_checks{
        RipTargetExpectation{.disp_offset = 0x07U,
            .next_ip_offset = 0x0CU,
            .target_rva = binding.source_slot_rva},
        RipTargetExpectation{.disp_offset = 0x20U,
            .next_ip_offset = 0x24U,
            .target_rva = binding.source_slot_rva},
    };
    if (!all_code_slices_match(image_bytes, binding.factory_rva, expected_slices) ||
        !all_rip_targets_match(image_bytes, binding.factory_rva, slot_checks)) {
        return std::nullopt;
    }

    const auto storage_rva = decode_rip_target_rva(image_bytes,
        {.base_rva = binding.factory_rva, .disp_offset = 0x14U, .next_ip_offset = 0x18U});
    const auto ctor_rva = decode_rip_target_rva(image_bytes,
        {.base_rva = binding.factory_rva, .disp_offset = 0x19U, .next_ip_offset = 0x1DU});
    if (!storage_rva || !ctor_rva ||
        !valid_radiation_storage_rva(image_bytes,
            sections,
            memory,
            {.source_slot_rva = binding.source_slot_rva, .storage_rva = *storage_rva})) {
        return std::nullopt;
    }

    const auto ctor_targets = inspect_og_radiation_ctor(image_bytes,
        sections,
        {.ctor_rva = *ctor_rva,
            .source_slot_rva = binding.source_slot_rva,
            .register_sink_rva = binding.register_sink_rva},
        memory);
    if (!ctor_targets) {
        return std::nullopt;
    }

    return RadiationFactoryTargets{
        .storage_rva = *storage_rva,
        .target_code_rva = *ctor_rva,
        .register_sink_rva = ctor_targets->register_sink_rva,
        .final_vtable_rva = ctor_targets->final_vtable_rva,
    };
}

} // namespace

std::optional<RadiationFactoryTargets> inspect_radiation_source_factory(
    std::span<const std::byte> image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    RadiationFactoryBinding binding,
    GameRuntime runtime,
    const inputnext::adapters::native::PeMemoryAccess& memory) noexcept {
    if (memory.accessible == nullptr) {
        return std::nullopt;
    }
    switch (runtime) {
    case GameRuntime::og_1_10_163:
        return inspect_og_radiation_source_factory(image_bytes, sections, binding, memory);
    case GameRuntime::ae_1_11_240:
        return inspect_ae_radiation_source_factory(image_bytes, sections, binding, memory);
    }
    return std::nullopt;
}

} // namespace fallout4_adapter::native
