#pragma once

#include "common/native/byte_patch.hpp"

namespace fallout4_adapter::native {

/// Exempts keyboard input from ControlMap's ignoreKeyboardMouse gate.
/// Install before game input processing begins.
[[nodiscard]] inputnext::adapters::native::PatchTransactionStatus
install_keyboard_bypass() noexcept;

} // namespace fallout4_adapter::native
