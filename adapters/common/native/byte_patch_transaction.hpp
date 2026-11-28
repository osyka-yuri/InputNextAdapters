#pragma once

#include "common/native/byte_patch.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>

namespace inputnext::adapters::native {

enum class PatchTransactionMode : std::uint8_t {
    apply_patch,
    verify_already_patched,
};

struct ByteWindowView {
    std::uintptr_t base_address{};
    std::span<const std::uint8_t> expected_bytes;
    std::size_t patch_offset{};
};

namespace detail {

[[nodiscard]] constexpr bool range_is_valid(ExecutableCodeRange range) noexcept {
    return range.base_address != 0U && range.size != 0U &&
           range.base_address <= std::numeric_limits<std::uintptr_t>::max() - range.size;
}

[[nodiscard]] constexpr bool span_within_range(std::uintptr_t base_address,
    std::size_t size,
    ExecutableCodeRange range) noexcept {
    if (base_address == 0U || size == 0U || !range_is_valid(range) ||
        base_address < range.base_address) {
        return false;
    }
    const auto offset = base_address - range.base_address;
    return offset <= range.size && size <= range.size - offset;
}

[[nodiscard]] constexpr bool validate_target_window(const ByteWindowView& window,
    const BytePatchTarget& target,
    ExecutableCodeRange range) noexcept {
    return window.expected_bytes.size() > 1U &&
           window.patch_offset < window.expected_bytes.size() &&
           std::byte{window.expected_bytes[window.patch_offset]} == target.expected_original &&
           span_within_range(window.base_address, window.expected_bytes.size(), range) &&
           window.base_address + window.patch_offset == target.address;
}

[[nodiscard]] constexpr bool window_contains_address(const ByteWindowView& window,
    std::uintptr_t address) noexcept {
    return address >= window.base_address &&
           (address - window.base_address) < window.expected_bytes.size();
}

template <std::size_t Count>
[[nodiscard]] constexpr bool validate_patch_targets(
    const std::array<BytePatchTarget, Count>& targets,
    std::span<const ByteWindowView> windows,
    ExecutableCodeRange range) noexcept {
    if constexpr (Count == 0U) {
        return false;
    }
    if (windows.size() != Count) {
        return false;
    }
    for (std::size_t index = 0U; index < Count; ++index) {
        if (targets[index].expected_original == targets[index].patched_value ||
            !validate_target_window(windows[index], targets[index], range)) {
            return false;
        }
    }
    for (std::size_t index = 0U; index < Count; ++index) {
        for (std::size_t other = index + 1U; other < Count; ++other) {
            if (window_contains_address(windows[index], targets[other].address) ||
                window_contains_address(windows[other], targets[index].address)) {
                return false;
            }
        }
    }
    return true;
}

template <std::size_t Count, BytePatchBackend Backend>
[[nodiscard]] PatchByteState inspect_byte_state(const std::array<BytePatchTarget, Count>& targets,
    Backend& backend) noexcept {
    std::size_t original_matches = 0U;
    std::size_t patched_matches = 0U;
    for (const auto& target : targets) {
        const auto observed = backend.read_byte(target.address);
        if (!observed) {
            return PatchByteState::unknown;
        }
        if (*observed == target.expected_original) {
            ++original_matches;
        } else if (*observed == target.patched_value) {
            ++patched_matches;
        } else {
            return PatchByteState::unknown;
        }
    }

    if (original_matches == Count) {
        return PatchByteState::original;
    }
    if (patched_matches == Count) {
        return PatchByteState::patched;
    }
    return PatchByteState::mixed;
}

template <BytePatchBackend Backend>
[[nodiscard]] bool verify_window_surroundings(std::span<const ByteWindowView> windows,
    Backend& backend) noexcept {
    for (const auto& window : windows) {
        for (std::size_t offset = 0U; offset < window.expected_bytes.size(); ++offset) {
            if (offset == window.patch_offset) {
                continue;
            }
            const auto observed = backend.read_byte(window.base_address + offset);
            if (!observed || *observed != std::byte{window.expected_bytes[offset]}) {
                return false;
            }
        }
    }
    return true;
}

template <std::size_t Count>
struct TransactionState {
    std::array<bool, Count> byte_modified{};
    std::array<bool, Count> cache_degraded{};
    std::array<bool, Count> protection_degraded{};
    bool any_site_modified{};
};

template <std::size_t Count>
[[nodiscard]] constexpr PatchByteState summarize_byte_state(
    const std::array<bool, Count>& byte_modified) noexcept {
    std::size_t modified_count = 0U;
    for (const bool modified : byte_modified) {
        if (modified) {
            ++modified_count;
        }
    }
    if (modified_count == 0U) {
        return PatchByteState::original;
    }
    if (modified_count == Count) {
        return PatchByteState::patched;
    }
    return PatchByteState::mixed;
}

template <std::size_t Count, BytePatchBackend Backend>
[[nodiscard]] PatchTransactionReport rollback_modified_sites(
    const std::array<BytePatchTarget, Count>& targets,
    Backend& backend,
    std::size_t failed_index,
    TransactionState<Count>& state) noexcept {
    std::uint32_t rollback_win32_error{};
    for (std::size_t step = failed_index + 1U; step > 0U; --step) {
        const std::size_t site_index = step - 1U;
        if (!state.byte_modified[site_index] && !state.protection_degraded[site_index]) {
            continue;
        }

        const auto rollback_result = backend.write_byte(BytePatchRequest{
            .address = targets[site_index].address,
            .value = targets[site_index].expected_original,
            .site_index = site_index,
        });
        if (rollback_win32_error == 0U && !rollback_result.succeeded()) {
            rollback_win32_error = rollback_result.win32_error;
        }
        if (rollback_result.written) {
            state.byte_modified[site_index] = false;
            state.cache_degraded[site_index] = !rollback_result.cache_flushed;
        }
        state.protection_degraded[site_index] = !rollback_result.protection_restored;
    }

    const PatchByteState remaining_state = summarize_byte_state(state.byte_modified);
    bool all_caches_ok = true;
    bool all_protections_ok = true;
    for (std::size_t site_index = 0U; site_index < Count; ++site_index) {
        if (state.cache_degraded[site_index]) {
            all_caches_ok = false;
        }
        if (state.protection_degraded[site_index]) {
            all_protections_ok = false;
        }
    }

    const bool fully_rolled_back =
        remaining_state == PatchByteState::original && all_caches_ok && all_protections_ok;
    return PatchTransactionReport{
        .status = fully_rolled_back ? PatchTransactionStatus::write_failed_rolled_back
                                    : PatchTransactionStatus::write_failed_partial,
        .byte_state = remaining_state,
        .all_caches_flushed = all_caches_ok,
        .all_protections_restored = all_protections_ok,
        .rollback_win32_error = rollback_win32_error,
    };
}

} // namespace detail

/// Verifies one signature window per target, then patches sequentially with rollback.
/// The caller must validate that the windows are readable and exclude concurrent execution
/// of the patch sites and changes to the windows or their protections during the transaction.
/// After an incomplete rollback, restarting the host is required before attempting another patch.
template <std::size_t Count, BytePatchBackend Backend>
[[nodiscard]] PatchTransactionReport apply_byte_patch_transaction(
    const std::array<BytePatchTarget, Count>& targets,
    std::span<const ByteWindowView> windows,
    ExecutableCodeRange range,
    Backend& backend,
    PatchTransactionMode mode = PatchTransactionMode::apply_patch) noexcept {
    if (!detail::validate_patch_targets(targets, windows, range)) {
        return PatchTransactionReport{
            .status = PatchTransactionStatus::rejected_plan,
            .byte_state = PatchByteState::unknown,
        };
    }
    // Re-verify live bytes before altering page protection.
    const PatchByteState initial_state = detail::inspect_byte_state(targets, backend);
    if (!detail::verify_window_surroundings(windows, backend)) {
        return PatchTransactionReport{
            .status = PatchTransactionStatus::verification_failed,
            .byte_state = initial_state,
        };
    }

    if (initial_state == PatchByteState::patched) {
        return PatchTransactionReport{
            .status = PatchTransactionStatus::already_patched,
            .byte_state = PatchByteState::patched,
        };
    }
    if (mode == PatchTransactionMode::verify_already_patched ||
        initial_state != PatchByteState::original) {
        return PatchTransactionReport{
            .status = PatchTransactionStatus::verification_failed,
            .byte_state = initial_state,
        };
    }
    if (!std::as_const(backend).can_write_targets(std::span<const BytePatchTarget>{targets})) {
        return PatchTransactionReport{
            .status = PatchTransactionStatus::rejected_plan,
            .byte_state = initial_state,
        };
    }

    detail::TransactionState<Count> state{};

    for (std::size_t index = 0U; index < Count; ++index) {
        const auto write_result = backend.write_byte(BytePatchRequest{
            .address = targets[index].address,
            .value = targets[index].patched_value,
            .site_index = index,
        });

        if (write_result.written) {
            state.byte_modified[index] = true;
            state.any_site_modified = true;
            state.cache_degraded[index] = !write_result.cache_flushed;
        }
        if (!write_result.protection_restored) {
            state.protection_degraded[index] = true;
            state.any_site_modified = true;
        }

        if (!write_result.succeeded()) {
            if (!state.any_site_modified) {
                return PatchTransactionReport{
                    .status = PatchTransactionStatus::write_failed_clean,
                    .byte_state = PatchByteState::original,
                    .apply_win32_error = write_result.win32_error,
                };
            }
            auto report = detail::rollback_modified_sites(targets, backend, index, state);
            report.apply_win32_error = write_result.win32_error;
            return report;
        }
    }

    return PatchTransactionReport{
        .status = PatchTransactionStatus::applied,
        .byte_state = PatchByteState::patched,
    };
}

} // namespace inputnext::adapters::native
