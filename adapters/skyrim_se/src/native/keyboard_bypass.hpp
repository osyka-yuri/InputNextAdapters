#pragma once

#include "common/native/byte_patch.hpp"
#include "native/runtime_version.hpp"

namespace skyrim_adapter::native {

/// Exempts keyboard input from ControlMap's ignoreKeyboardMouse gate.
/// Install before game input processing begins using the runtime admitted by SKSE.
[[nodiscard]] inputnext::adapters::native::PatchTransactionStatus install_keyboard_bypass(
    GameVersion runtime_version) noexcept;

} // namespace skyrim_adapter::native
