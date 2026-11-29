#pragma once

#include "common/native/byte_patch.hpp"

#include <cstdint>

namespace skyrim_adapter::native {

/// Exempts keyboard input from InputManager::ReceiveEvent's ignoreKeyboardMouse gate.
/// Install synchronously during SKSEPlugin_Load before engine input loops begin.
[[nodiscard]] inputnext::adapters::native::PatchTransactionStatus install_keyboard_bypass(
    std::uint32_t runtime_version) noexcept;

} // namespace skyrim_adapter::native
