#pragma once

#include "common/native/pe_image.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <utility>

namespace fallout4_adapter::native {
struct OptionalIdMapping {
    std::uint64_t id{};
    std::uint64_t offset{};
};

inline constexpr std::uint32_t radiation_factory_expected_size = 0xC7U;

using OptionalAddressKind = inputnext::adapters::native::PeAddressKind;

struct OptionalAddressRequest {
    std::uint64_t id{};
    std::uint32_t width{};
    OptionalAddressKind kind{OptionalAddressKind::code};
};

template <std::size_t Count>
struct OptionalAddressResult {
    std::array<std::uint32_t, Count> rvas{};
    std::array<bool, Count> available{};
};

template <std::size_t Count, class MappingRange>
[[nodiscard]] OptionalAddressResult<Count> resolve_optional_addresses(const MappingRange& mappings,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    std::uint32_t image_size,
    const std::array<OptionalAddressRequest, Count>& requests) noexcept {
    OptionalAddressResult<Count> result{};
    std::array<bool, Count> found{};
    // Iterate the public inverse-table view exactly once. Missing IDs stay unavailable.
    for (const auto& mapping : mappings) {
        for (std::size_t index = 0; index < Count; ++index) {
            if (!found[index] && mapping.id == requests[index].id && mapping.offset <= UINT32_MAX) {
                result.rvas[index] = static_cast<std::uint32_t>(mapping.offset);
                found[index] = true;
            }
        }
    }
    for (std::size_t index = 0; index < Count; ++index) {
        result.available[index] =
            found[index] && inputnext::adapters::native::section_contains_rva(sections,
                                image_size,
                                result.rvas[index],
                                requests[index].width,
                                requests[index].kind);
    }
    return result;
}

template <class Value>
[[nodiscard]] inline const Value* aligned_image_slot(std::span<const std::byte> image_bytes,
    std::uint32_t rva) noexcept {
    if (rva > image_bytes.size() || sizeof(Value) > image_bytes.size() - rva) {
        return nullptr;
    }
    const auto* const address = image_bytes.data() + rva;
    if ((reinterpret_cast<std::uintptr_t>(address) % alignof(Value)) != 0U) {
        return nullptr;
    }
    return reinterpret_cast<const Value*>(address);
}

struct RadiationFactoryBinding {
    std::uint32_t factory_rva{};
    std::uint32_t source_slot_rva{};
};

[[nodiscard]] inline bool valid_radiation_source_factory(std::span<const std::byte> code,
    RadiationFactoryBinding binding) noexcept {
    if (code.size() < radiation_factory_expected_size ||
        binding.factory_rva > UINT32_MAX - radiation_factory_expected_size) {
        return false;
    }

    // Verified Fallout4.exe 1.11.240.0 ID 2248914 (RVA [0x1055230, 0x10552F7), 0xC7 bytes):
    //   +0x00: 48 83 EC 28                 sub rsp, 28h
    //   +0x04: 48 83 3D <disp32> 00         cmp qword ptr [slot], 0
    //   +0x0C: 0F 85 B0 00 00 00           jne +0xB0 (epilogue at +0xC2)
    //   +0x1E: 48 8B 19                    mov rbx, qword ptr [rcx]
    //   +0x43: 48 89 3D <disp32>            mov qword ptr [slot], rdi
    //   +0xB6: 48 89 3D <disp32>            mov qword ptr [slot], rdi
    //   +0xC2: 48 83 C4 28 C3              add rsp, 28h; ret
    constexpr std::array<std::byte, 7> prologue{
        std::byte{0x48},
        std::byte{0x83},
        std::byte{0xEC},
        std::byte{0x28},
        std::byte{0x48},
        std::byte{0x83},
        std::byte{0x3D},
    };
    constexpr std::array<std::byte, 7> jne_to_epilogue{
        std::byte{0x00},
        std::byte{0x0F},
        std::byte{0x85},
        std::byte{0xB0},
        std::byte{0x00},
        std::byte{0x00},
        std::byte{0x00},
    };
    constexpr std::array<std::byte, 3> deref_kill_slot{
        std::byte{0x48},
        std::byte{0x8B},
        std::byte{0x19},
    };
    constexpr std::array<std::byte, 3> mov_slot_opcode{
        std::byte{0x48},
        std::byte{0x89},
        std::byte{0x3D},
    };
    constexpr std::array<std::byte, 5> epilogue{
        std::byte{0x48},
        std::byte{0x83},
        std::byte{0xC4},
        std::byte{0x28},
        std::byte{0xC3},
    };

    const auto equals_at = [&](std::size_t offset, std::span<const std::byte> expected) noexcept {
        return std::memcmp(code.data() + offset, expected.data(), expected.size()) == 0;
    };
    const auto rip_target_matches_slot = [&](std::size_t disp_offset,
                                             std::uint32_t next_ip_offset) noexcept {
        std::int32_t disp{};
        std::memcpy(&disp, code.data() + disp_offset, sizeof(disp));
        const auto target_rva = static_cast<std::int64_t>(binding.factory_rva) +
                                static_cast<std::int64_t>(next_ip_offset) + disp;
        return std::cmp_equal(target_rva, binding.source_slot_rva);
    };

    return equals_at(0x00U, prologue) && equals_at(0x0BU, jne_to_epilogue) &&
           equals_at(0x1EU, deref_kill_slot) && equals_at(0x43U, mov_slot_opcode) &&
           equals_at(0xB6U, mov_slot_opcode) && equals_at(0xC2U, epilogue) &&
           rip_target_matches_slot(0x07U, 0x0CU) && rip_target_matches_slot(0x46U, 0x4AU) &&
           rip_target_matches_slot(0xB9U, 0xBDU);
}
} // namespace fallout4_adapter::native
