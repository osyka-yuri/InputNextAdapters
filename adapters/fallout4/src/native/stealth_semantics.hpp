#pragma once

#include "native/runtime_profile.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace fallout4_adapter::native {

inline constexpr std::uint32_t actor_is_sneaking_inspect_bytes = 0x27U;
inline constexpr std::uint32_t detection_level_inspect_bytes = 0x50U;

namespace detail {

[[nodiscard]] constexpr bool bytes_match_at(std::span<const std::byte> code,
    std::size_t offset,
    std::span<const std::uint8_t> expected) noexcept {
    if (offset > code.size() || expected.size() > code.size() - offset) {
        return false;
    }
    for (std::size_t index = 0U; index < expected.size(); ++index) {
        if (std::to_integer<std::uint8_t>(code[offset + index]) != expected[index]) {
            return false;
        }
    }
    return true;
}

struct DetectionBodyOffsets {
    std::size_t clear_out_offset{};
    std::size_t baseline_offset{};
    std::size_t actor_count_offset{};
};

[[nodiscard]] constexpr const DetectionBodyOffsets* detection_body_offsets(
    GameRuntime runtime) noexcept {
    // Verified Fallout4.exe 1.10.163.0 (`0xF0F190`) and 1.11.240.0 (`0xDB66B0`) exact offsets
    // beyond the function prologue:
    //   clear_out_offset:   41 89 08           mov [r8], ecx       (zero `a_outReason`)
    //   baseline_offset:    BE 18 FC FF FF     mov esi, -1000      (baseline score)
    //   actor_count_offset: 8B 43 50           mov eax, [rbx+50h]  (`highActorHandles` count)
    static constexpr DetectionBodyOffsets og_offsets{
        .clear_out_offset = 0x1EU,
        .baseline_offset = 0x33U,
        .actor_count_offset = 0x47U,
    };
    static constexpr DetectionBodyOffsets ae_offsets{
        .clear_out_offset = 0x23U,
        .baseline_offset = 0x26U,
        .actor_count_offset = 0x48U,
    };
    switch (runtime) {
    case GameRuntime::og_1_10_163:
        return &og_offsets;
    case GameRuntime::ae_1_11_240:
        return &ae_offsets;
    }
    return nullptr;
}

} // namespace detail

/// Confirms the semantic body of `Actor::IsSneaking` (`boolFlags` + `ActorState` offset) at exact
/// entry-relative offsets after `[0x00, 0x0F)` so external prologue detours remain compatible.
[[nodiscard]] constexpr bool valid_is_sneaking_body(std::span<const std::byte> code) noexcept {
    if (code.size() < actor_is_sneaking_inspect_bytes) {
        return false;
    }
    // Common to Fallout 4 1.10.163.0 (`0x243E0`) and 1.11.240.0 (`0x666050`):
    //   +0x0F: 25 00 38 00 00 3D 00 08 00 00   and eax, 3800h; cmp eax, 800h
    //   +0x1B: BA 00 04 00 00 48 81 C1 28 01 00 00   mov edx, 400h; add rcx, 128h
    constexpr std::array<std::uint8_t, 10U>
        sneak_flag_mask{0x25U, 0x00U, 0x38U, 0x00U, 0x00U, 0x3DU, 0x00U, 0x08U, 0x00U, 0x00U};
    constexpr std::array<std::uint8_t, 12U> actor_state_shift{0xBAU,
        0x00U,
        0x04U,
        0x00U,
        0x00U,
        0x48U,
        0x81U,
        0xC1U,
        0x28U,
        0x01U,
        0x00U,
        0x00U};
    return detail::bytes_match_at(code, 0x0FU, sneak_flag_mask) &&
           detail::bytes_match_at(code, 0x1BU, actor_state_shift);
}

/// Confirms the semantic body of `ProcessLists::RequestHighestDetectionLevelAgainstActor` at
/// runtime-exact entry-relative offsets beyond the prologue so RVA+-N shifts and unrelated
/// functions are rejected while prologue detour hooks remain compatible.
[[nodiscard]] constexpr bool valid_highest_detection_body(GameRuntime runtime,
    std::span<const std::byte> code) noexcept {
    const auto* const offsets = detail::detection_body_offsets(runtime);
    if (!offsets || code.size() < detection_level_inspect_bytes) {
        return false;
    }
    constexpr std::array<std::uint8_t, 3U> clear_out_param{0x41U, 0x89U, 0x08U};
    constexpr std::array<std::uint8_t, 5U> baseline_score{0xBEU, 0x18U, 0xFCU, 0xFFU, 0xFFU};
    constexpr std::array<std::uint8_t, 3U> actor_array_size{0x8BU, 0x43U, 0x50U};

    return detail::bytes_match_at(code, offsets->clear_out_offset, clear_out_param) &&
           detail::bytes_match_at(code, offsets->baseline_offset, baseline_score) &&
           detail::bytes_match_at(code, offsets->actor_count_offset, actor_array_size);
}

} // namespace fallout4_adapter::native
