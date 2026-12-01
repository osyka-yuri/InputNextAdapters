#pragma once

#include "common/native/pe_image.hpp"
#include "native/runtime_profile.hpp"

#include <F4SE/Impl/PCH.h>
#include <RE/B/BSSpinLock.h>
#include <RE/B/BSTEvent.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace fallout4_adapter::native {
struct WeaponFiredEvent;

[[nodiscard]] constexpr std::optional<std::uintptr_t> register_weapon_fired_rva(
    GameRuntime runtime) noexcept {
    switch (runtime) {
    case GameRuntime::og_1_10_163:
        return 0x34A970U;
    case GameRuntime::ae_1_11_240:
        return 0x476000U;
    }
    return std::nullopt;
}

struct ShotFacts {
    std::uintptr_t shooter_address{};
    std::uint64_t weapon_identity{};
};

// Validated against the supported runtime and required instruction signatures.
[[nodiscard]] bool bindings_available() noexcept;
/// Returns the PE64-mapped host module byte extent (`[base, base + SizeOfImage)`).
/// Callers must still verify section bounds and runtime page accessibility via VirtualQuery before
/// reading arbitrary ranges, because header validation alone does not guarantee page readability.
[[nodiscard]] std::span<const std::byte> checked_image_bytes() noexcept;
[[nodiscard]] std::uintptr_t checked_image_base() noexcept;
[[nodiscard]] std::size_t checked_image_size() noexcept;
[[nodiscard]] std::span<const inputnext::adapters::native::ImageSectionRange>
checked_image_sections() noexcept;
/// Returns a validated executable code entry inside the host image, or `nullptr` if unavailable,
/// outside an executable PE section, or not backed by committed executable pages.
[[nodiscard]] void* checked_code_pointer(std::uintptr_t rva,
    std::uint32_t expected_size = 1U) noexcept;
// Borrowed engine locks; valid only while the validated executable remains loaded.
[[nodiscard]] RE::BSReadWriteLock* input_context_stack_lock() noexcept;
[[nodiscard]] RE::BSReadWriteLock* menu_stack_lock() noexcept;
[[nodiscard]] bool register_weapon_fired(const RE::BSTEventSink<WeaponFiredEvent>* sink) noexcept;
// Consume only during the synchronous native callback; no engine pointer escapes.
[[nodiscard]] std::optional<ShotFacts> decode_weapon_fired(const WeaponFiredEvent& event) noexcept;
} // namespace fallout4_adapter::native
