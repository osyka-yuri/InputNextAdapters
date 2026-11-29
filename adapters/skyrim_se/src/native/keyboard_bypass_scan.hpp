#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>

namespace skyrim_adapter::native {

inline constexpr std::uint8_t original_ja_opcode = 0x77U;
inline constexpr std::uint8_t patched_jne_opcode = 0x75U;

namespace detail {

struct GateMatch {
    std::size_t window_begin{};
    std::size_t window_end{};
    std::size_t branch_offset{};
};

inline constexpr std::uint8_t rex_b_prefix = 0x41U;

[[nodiscard]] constexpr bool is_cmp_mem_disp32_modrm(std::uint8_t value) noexcept {
    return value >= 0xB8U && value <= 0xBFU;
}

[[nodiscard]] constexpr bool is_cmp_reg32_imm8_modrm(std::uint8_t value) noexcept {
    return value >= 0xF8U;
}

[[nodiscard]] inline std::uint32_t read_u32_le(std::span<const std::byte> bytes,
    std::size_t offset) noexcept {
    std::uint32_t value{};
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

[[nodiscard]] inline std::uint8_t byte_at(std::span<const std::byte> bytes,
    std::size_t offset) noexcept {
    return std::to_integer<std::uint8_t>(bytes[offset]);
}

struct CmpMemZeroJeMatch {
    std::uint8_t modrm{};
    std::uint32_t disp32{};
    std::size_t je_target{};
    std::size_t next_offset{};
};

struct ActivateGuardPattern {
    std::size_t gate_opcode_offset{};
    bool has_rex_b_prefix{};
    std::uint8_t modrm{};
    std::uint32_t activate_guard_offset{};
};

[[nodiscard]] inline std::optional<std::size_t> decode_forward_rel8(std::span<const std::byte> code,
    std::size_t opcode_offset,
    std::uint8_t expected_opcode) noexcept {
    if (opcode_offset > code.size() || code.size() - opcode_offset < 2U ||
        byte_at(code, opcode_offset) != expected_opcode) {
        return std::nullopt;
    }
    const std::uint8_t raw_disp = byte_at(code, opcode_offset + 1U);
    if (raw_disp == 0U || raw_disp >= 0x80U) {
        return std::nullopt;
    }
    const std::size_t next_offset = opcode_offset + 2U;
    const auto jump_distance = static_cast<std::size_t>(raw_disp);
    if (jump_distance >= code.size() - next_offset) {
        return std::nullopt;
    }
    return next_offset + jump_distance;
}

[[nodiscard]] inline std::optional<CmpMemZeroJeMatch>
parse_cmp_mem_zero_je(std::span<const std::byte> code, std::size_t cmp_opcode_offset) noexcept {
    if (cmp_opcode_offset > code.size() || code.size() - cmp_opcode_offset < 9U ||
        byte_at(code, cmp_opcode_offset) != 0x80U) {
        return std::nullopt;
    }

    const std::uint8_t modrm = byte_at(code, cmp_opcode_offset + 1U);
    if (!is_cmp_mem_disp32_modrm(modrm)) {
        return std::nullopt;
    }

    std::size_t cursor = cmp_opcode_offset + 2U;
    if (modrm == 0xBCU) {
        if (cursor > code.size() || code.size() - cursor < 8U || byte_at(code, cursor) != 0x24U) {
            return std::nullopt;
        }
        ++cursor;
    }

    if (cursor > code.size() || code.size() - cursor < 7U || byte_at(code, cursor + 4U) != 0x00U) {
        return std::nullopt;
    }

    const auto je_target = decode_forward_rel8(code, cursor + 5U, 0x74U);
    if (!je_target) {
        return std::nullopt;
    }

    return CmpMemZeroJeMatch{
        .modrm = modrm,
        .disp32 = read_u32_le(code, cursor),
        .je_target = *je_target,
        .next_offset = cursor + 7U,
    };
}

[[nodiscard]] inline std::optional<std::size_t> consume_cmp_reg32_imm8(
    std::span<const std::byte> code,
    std::size_t offset,
    std::byte expected_imm8) noexcept {
    if (offset < code.size() && byte_at(code, offset) == rex_b_prefix) {
        ++offset;
    }
    if (offset > code.size() || code.size() - offset < 3U || byte_at(code, offset) != 0x83U ||
        !is_cmp_reg32_imm8_modrm(byte_at(code, offset + 1U)) ||
        code[offset + 2U] != expected_imm8) {
        return std::nullopt;
    }
    return offset + 3U;
}

[[nodiscard]] inline std::optional<std::size_t> guard_window_begin(std::span<const std::byte> code,
    std::size_t guard_start) noexcept {
    if (guard_start == 0U) {
        return 0U;
    }
    const auto previous = byte_at(code, guard_start - 1U);
    const bool could_be_address_prefix = (previous >= 0x40U && previous <= 0x4FU) ||
                                         previous == 0x64U || previous == 0x65U ||
                                         previous == 0x67U;
    if (!could_be_address_prefix) {
        return guard_start - 1U;
    }

    // The verified second site follows CMP EAX, R9D and a short JE with displacement 0x4B.
    if (guard_start >= 5U && previous == 0x4BU && byte_at(code, guard_start - 5U) == 0x41U &&
        byte_at(code, guard_start - 4U) == 0x3BU && byte_at(code, guard_start - 3U) == 0xC1U &&
        decode_forward_rel8(code, guard_start - 2U, 0x74U)) {
        return guard_start - 5U;
    }
    return std::nullopt;
}

[[nodiscard]] inline std::optional<std::size_t> match_activate_guard(
    std::span<const std::byte> code,
    const ActivateGuardPattern& expected) noexcept {
    const std::size_t prefix_size = expected.has_rex_b_prefix ? 1U : 0U;
    if (expected.gate_opcode_offset < prefix_size) {
        return std::nullopt;
    }
    const std::size_t cmp_start = expected.gate_opcode_offset - prefix_size;
    const std::size_t sib_size = (expected.modrm == 0xBCU) ? 1U : 0U;
    const std::size_t cmp_je_size = prefix_size + 2U + sib_size + 4U + 1U + 2U;
    if (cmp_start < cmp_je_size + 2U) {
        return std::nullopt;
    }

    const std::size_t search_end = cmp_start - cmp_je_size;
    const std::size_t min_start =
        (cmp_start > cmp_je_size + 24U) ? (cmp_start - cmp_je_size - 24U) : 0U;

    for (std::size_t candidate = search_end + 1U; candidate > min_start; --candidate) {
        const std::size_t guard_start = candidate - 1U;
        if (expected.has_rex_b_prefix && byte_at(code, guard_start) != rex_b_prefix) {
            continue;
        }
        const auto guard_match = parse_cmp_mem_zero_je(code, guard_start + prefix_size);
        if (guard_match && guard_match->disp32 == expected.activate_guard_offset &&
            guard_match->modrm == expected.modrm && guard_match->je_target == cmp_start) {
            return guard_window_begin(code, guard_start);
        }
    }
    return std::nullopt;
}

/// Matches ControlMap::ignoreActivateDisabledEvents (offset + 1) with the gate's base register.
[[nodiscard]] inline std::optional<std::size_t> find_activate_guard(std::span<const std::byte> code,
    const ActivateGuardPattern& query) noexcept {
    auto pattern = query;
    pattern.has_rex_b_prefix = query.gate_opcode_offset > 0U &&
                               byte_at(code, query.gate_opcode_offset - 1U) == rex_b_prefix;
    return match_activate_guard(code, pattern);
}

/// Matches the paired ControlMap flags and their branches in AMD64 code.
[[nodiscard]] inline std::optional<GateMatch> match_gate_at(std::span<const std::byte> code,
    std::size_t cmp_opcode_offset,
    std::uint32_t ignore_keyboard_mouse_offset) noexcept {
    const auto gate_cmp = parse_cmp_mem_zero_je(code, cmp_opcode_offset);
    if (!gate_cmp || gate_cmp->disp32 != ignore_keyboard_mouse_offset) {
        return std::nullopt;
    }

    const auto branch_offset =
        consume_cmp_reg32_imm8(code, gate_cmp->next_offset, std::byte{0x01U});
    if (!branch_offset || *branch_offset >= code.size()) {
        return std::nullopt;
    }

    const auto branch_opcode = byte_at(code, *branch_offset);
    if (branch_opcode != original_ja_opcode && branch_opcode != patched_jne_opcode) {
        return std::nullopt;
    }
    const auto branch_target = decode_forward_rel8(code, *branch_offset, branch_opcode);
    if (!branch_target || *branch_target != gate_cmp->je_target) {
        return std::nullopt;
    }

    const auto post_cmp_end = consume_cmp_reg32_imm8(code, *branch_offset + 2U, std::byte{0xFFU});
    if (!post_cmp_end || *branch_target < *post_cmp_end) {
        return std::nullopt;
    }

    const auto guard_start = find_activate_guard(code,
        ActivateGuardPattern{
            .gate_opcode_offset = cmp_opcode_offset,
            .modrm = gate_cmp->modrm,
            .activate_guard_offset = ignore_keyboard_mouse_offset + 1U,
        });
    if (!guard_start) {
        return std::nullopt;
    }
    return GateMatch{
        .window_begin = *guard_start,
        .window_end = *post_cmp_end,
        .branch_offset = *branch_offset,
    };
}

} // namespace detail
} // namespace skyrim_adapter::native
