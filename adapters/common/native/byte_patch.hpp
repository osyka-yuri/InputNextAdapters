#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace inputnext::adapters::native {

/// Requires a validated code address.
struct BytePatchRequest {
    std::uintptr_t address{};
    std::byte value{};
    std::size_t site_index{};
};

struct BytePatchResult {
    bool written{};
    bool cache_flushed{};
    bool protection_restored{};
    std::uint32_t win32_error{};

    [[nodiscard]] constexpr bool succeeded() const noexcept {
        return written && cache_flushed && protection_restored;
    }
};

struct BytePatchTarget {
    std::uintptr_t address{};
    std::byte expected_original{};
    std::byte patched_value{};
};

struct ExecutableCodeRange {
    std::uintptr_t base_address{};
    std::size_t size{};
};

enum class PatchTransactionStatus : std::uint8_t {
    applied,
    already_patched,
    rejected_plan,
    verification_failed,
    write_failed_clean,
    write_failed_rolled_back,
    write_failed_partial,
};

enum class PatchByteState : std::uint8_t {
    original,
    patched,
    mixed,
    unknown,
};

/// Cache and protection flags reflect operations performed by this transaction only.
/// The error fields report the first available Win32 error in each phase.
struct PatchTransactionReport {
    PatchTransactionStatus status{PatchTransactionStatus::rejected_plan};
    PatchByteState byte_state{PatchByteState::unknown};
    bool all_caches_flushed{true};
    bool all_protections_restored{true};
    std::uint32_t apply_win32_error{};
    std::uint32_t rollback_win32_error{};
};

/// Semantic contract for transaction backends:
/// - `can_write_targets(targets)`: checks backend constraints on writes without changing memory.
///   The transaction may read the windows before this check or return without calling it.
/// - `read_byte(address)`: callers must pass committed, readable addresses (`noexcept` does not
///   trap OS access violations); reads the live byte without mutating memory.
/// - `write_byte(request)`: `written == false` guarantees the target byte was not modified;
///   `protection_restored` reports whether original page protection remains intact (`true` if
///   protection was never changed or was restored); `cache_flushed` reflects instruction cache
///   synchronization when `written == true`. Each `site_index` must remain bound to one address for
///   the transaction's lifetime (idempotent re-checks at identical sites are allowed).
template <class Backend>
concept BytePatchBackend = requires(Backend& backend,
    const Backend& preflight,
    std::span<const BytePatchTarget> targets,
    std::uintptr_t address,
    BytePatchRequest request) {
    { preflight.can_write_targets(targets) } noexcept -> std::same_as<bool>;
    { backend.read_byte(address) } noexcept -> std::same_as<std::optional<std::byte>>;
    { backend.write_byte(request) } noexcept -> std::same_as<BytePatchResult>;
};

} // namespace inputnext::adapters::native
