#pragma once

#include "common/native/byte_patch.hpp"
#include "common/tests/native/scripted_byte_patch_backend.hpp"
#include "native/keyboard_bypass_plan.hpp"
#include "native/runtime_version.hpp"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace skyrim_adapter::native::tests {

using TestScriptedBackend =
    inputnext::adapters::native::testing::ScriptedBytePatchBackend<required_gate_count>;

static_assert(inputnext::adapters::native::BytePatchBackend<TestScriptedBackend>);

inline constexpr std::uint32_t test_text_rva = 0x00CEF000U;
inline constexpr std::size_t test_text_size = 0x3000U;
inline constexpr std::array<std::size_t, 2> scanned_window_offsets{0x180U, 0x11C0U};

[[nodiscard]] inline std::vector<std::byte> make_code_buffer(std::size_t size,
    std::uint8_t fill = 0xCCU) {
    return std::vector<std::byte>(size, std::byte{fill});
}

inline void write_bytes(std::vector<std::byte>& buffer,
    std::size_t offset,
    std::span<const std::uint8_t> bytes) {
    REQUIRE(offset <= buffer.size());
    REQUIRE(bytes.size() <= buffer.size() - offset);
    std::ranges::transform(bytes,
        buffer.begin() + static_cast<std::ptrdiff_t>(offset),
        [](std::uint8_t value) noexcept { return std::byte{value}; });
}

[[nodiscard]] constexpr std::size_t signature_offset(std::size_t index) noexcept {
    return keyboard_gate_signatures[index].window_rva - test_text_rva;
}

[[nodiscard]] inline std::vector<std::byte> make_verified_code() {
    auto code = make_code_buffer(test_text_size);
    for (const auto& signature : keyboard_gate_signatures) {
        write_bytes(code, signature.window_rva - test_text_rva, signature.expected_window);
    }
    return code;
}

[[nodiscard]] inline std::vector<std::byte> make_scannable_code(std::uint8_t field_low_byte) {
    auto code = make_code_buffer(test_text_size);
    for (std::size_t i = 0; i < scanned_window_offsets.size(); ++i) {
        write_bytes(code, scanned_window_offsets[i], keyboard_gate_signatures[i].expected_window);
        // The first comparison checks the adjacent activate flag.
        code[scanned_window_offsets[i] + 2U] =
            std::byte{static_cast<std::uint8_t>(field_low_byte + 1U)};
    }
    // The following keyboard comparison has different positions in the two windows.
    code[scanned_window_offsets[0] + 16U] = std::byte{field_low_byte};
    code[scanned_window_offsets[1] + 17U] = std::byte{field_low_byte};
    return code;
}

[[nodiscard]] inline ControlMapBypassPlan plan_code(std::span<const std::byte> code,
    GameVersion version = verified_keyboard_bypass_version) noexcept {
    return plan_control_map_keyboard_bypass(ControlMapCodeView{
        .code_bytes = code,
        .code_rva = test_text_rva,
        .version = version,
    });
}

} // namespace skyrim_adapter::native::tests
