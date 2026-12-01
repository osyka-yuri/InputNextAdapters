#pragma once

#include "common/native/byte_patch.hpp"
#include "common/native/pe_image.hpp"
#include "common/tests/native/scripted_byte_patch_backend.hpp"
#include "native/keyboard_bypass_plan.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fallout4_adapter::native::tests {

using inputnext::adapters::native::image_section_execute;
using inputnext::adapters::native::image_section_read;
using inputnext::adapters::native::image_section_write;
using inputnext::adapters::native::ImageSectionRange;

inline constexpr std::uint32_t text_section_rva = 0x1000U;
inline constexpr std::uint32_t synthetic_image_size = 0x1680000U;

using TestScriptedBackend = inputnext::adapters::native::testing::ScriptedBytePatchBackend<
    ae_keyboard_gate_signatures.size()>;

static_assert(inputnext::adapters::native::BytePatchBackend<TestScriptedBackend>);

inline std::array<ImageSectionRange, 1> executable_sections(
    std::uint32_t characteristics = image_section_execute | image_section_read) {
    return {
        ImageSectionRange{
            .rva = text_section_rva,
            .size = synthetic_image_size - text_section_rva,
            .characteristics = characteristics,
        },
    };
}

inline void write_signature_windows(std::vector<std::byte>& image, std::uint8_t gate_byte) {
    for (const auto& signature : ae_keyboard_gate_signatures) {
        std::ranges::transform(signature.expected_window,
            image.begin() + static_cast<std::ptrdiff_t>(signature.window_rva),
            [](std::uint8_t value) noexcept { return std::byte{value}; });
        image[static_cast<std::size_t>(signature.patch_rva())] = std::byte{gate_byte};
    }
}

} // namespace fallout4_adapter::native::tests
