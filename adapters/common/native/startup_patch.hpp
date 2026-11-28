#pragma once

#include "common/native/byte_patch.hpp"

#include <concepts>

namespace inputnext::adapters::native {

/// Finalizes an optional patch after owner startup. The caller retains escaped callbacks.
template <class StartStatus, class Install, class EnterInert>
requires requires(const Install& install, const EnterInert& enter_inert) {
    { install() } noexcept -> std::same_as<PatchTransactionStatus>;
    { enter_inert() } noexcept -> std::same_as<void>;
}
[[nodiscard]] StartStatus complete_startup_patch(StartStatus started,
    bool enabled,
    const Install& install,
    const EnterInert& enter_inert) noexcept {
    if (started == StartStatus::active && enabled &&
        install() == PatchTransactionStatus::write_failed_partial) {
        enter_inert();
        return StartStatus::retained_inert;
    }
    return started;
}

} // namespace inputnext::adapters::native
