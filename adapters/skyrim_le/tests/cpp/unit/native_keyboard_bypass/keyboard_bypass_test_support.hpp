#pragma once

#include "common/native/byte_patch.hpp"
#include "common/tests/native/scripted_byte_patch_backend.hpp"
#include "native/keyboard_bypass_plan.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace skyrim_adapter::native::tests {

using TestScriptedBackend =
    inputnext::adapters::native::testing::ScriptedBytePatchBackend<required_gate_count>;

static_assert(inputnext::adapters::native::BytePatchBackend<TestScriptedBackend>);

inline constexpr std::uint32_t text_section_rva = 0x1000U;
inline constexpr std::uint32_t synthetic_image_size = 0x00668000U;
inline constexpr std::uint32_t synthetic_text_size = synthetic_image_size - text_section_rva;

inline std::array<ImageSectionRange, 1> executable_sections(
    std::uint32_t characteristics = image_section_execute | image_section_read) noexcept {
    return {
        ImageSectionRange{
            .rva = text_section_rva,
            .size = synthetic_text_size,
            .characteristics = characteristics,
        },
    };
}

inline void write_gate_window(std::span<std::byte> image,
    std::uint8_t gate_opcode = original_jne_opcode) noexcept {
    const auto begin = static_cast<std::size_t>(control_map_gate_signature.window_rva);
    const auto& window = control_map_gate_signature.expected_window;
    for (std::size_t index = 0U; index < window.size(); ++index) {
        image[begin + index] = std::byte{
            index == control_map_gate_signature.patch_offset ? gate_opcode : window[index]};
    }
}

template <class T>
inline void write_le(std::span<std::byte> buffer, std::size_t offset, T value) noexcept {
    std::memcpy(buffer.data() + offset, &value, sizeof(T));
}

struct SyntheticSectionSpec {
    std::uint32_t virtual_size{};
    std::uint32_t virtual_address{};
    std::uint32_t raw_size{};
    std::uint32_t characteristics{};
};

struct SyntheticPeOptions {
    std::uint16_t machine{pe_detail::file_machine_i386};
    std::uint16_t optional_magic{pe_detail::optional_hdr32_magic};
    std::uint16_t optional_header_size{
        static_cast<std::uint16_t>(pe_detail::optional_header32_min_size)};
    std::uint32_t size_of_image{synthetic_image_size};
    std::uint32_t size_of_headers{0x400U};
    std::uint32_t section_alignment{0x1000U};
    std::uint32_t lfanew{0x130U};
    std::size_t buffer_size{pe_header_probe_size};
};

inline std::vector<std::byte> build_synthetic_pe32(std::span<const SyntheticSectionSpec> sections,
    const SyntheticPeOptions& options = {}) {
    std::vector<std::byte> image(options.buffer_size, std::byte{0});
    write_le<std::uint16_t>(image, 0U, pe_detail::dos_signature);
    write_le<std::int32_t>(image,
        pe_detail::dos_lfanew_offset,
        static_cast<std::int32_t>(options.lfanew));

    write_le<std::uint32_t>(image, options.lfanew, pe_detail::nt_signature);
    const std::size_t file_offset = options.lfanew + pe_detail::nt_file_header_offset;
    write_le<std::uint16_t>(image, file_offset + pe_detail::file_machine_offset, options.machine);
    write_le<std::uint16_t>(image,
        file_offset + pe_detail::file_sections_offset,
        static_cast<std::uint16_t>(sections.size()));
    write_le<std::uint16_t>(image,
        file_offset + pe_detail::file_optional_size_offset,
        options.optional_header_size);

    const std::size_t optional_offset = options.lfanew + pe_detail::nt_optional_header_offset;
    write_le<std::uint16_t>(image, optional_offset, options.optional_magic);
    write_le<std::uint32_t>(image,
        optional_offset + pe_detail::optional_section_alignment_offset,
        options.section_alignment);
    write_le<std::uint32_t>(image,
        optional_offset + pe_detail::optional_size_of_image_offset,
        options.size_of_image);
    write_le<std::uint32_t>(image,
        optional_offset + pe_detail::optional_size_of_headers_offset,
        options.size_of_headers);

    const std::size_t first_section = optional_offset + options.optional_header_size;
    for (std::size_t index = 0U; index < sections.size(); ++index) {
        const std::size_t entry = first_section + (index * pe_detail::section_header_size);
        write_le<std::uint32_t>(image,
            entry + pe_detail::section_virtual_size_offset,
            sections[index].virtual_size);
        write_le<std::uint32_t>(image,
            entry + pe_detail::section_virtual_address_offset,
            sections[index].virtual_address);
        write_le<std::uint32_t>(image,
            entry + pe_detail::section_raw_size_offset,
            sections[index].raw_size);
        write_le<std::uint32_t>(image,
            entry + pe_detail::section_characteristics_offset,
            sections[index].characteristics);
    }
    return image;
}

} // namespace skyrim_adapter::native::tests
