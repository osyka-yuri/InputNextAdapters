#pragma once

#include "native/bindings.hpp"
#include "native/dispatch.hpp"
#include "native/runtime_profile.hpp"
#include "native/ui_capture.hpp"

#include <array>
#include <cstdint>
#include <span>

namespace fallout4_adapter::native::detail {

struct SignatureCheck {
    std::uintptr_t rva{};
    std::span<const std::uint8_t> bytes;
};

[[nodiscard]] consteval std::uintptr_t rip_target_rva(std::uintptr_t instruction_rva,
    std::span<const std::uint8_t> bytes) noexcept {
    const std::uint32_t raw = static_cast<std::uint32_t>(bytes[3]) |
                              (static_cast<std::uint32_t>(bytes[4]) << 8U) |
                              (static_cast<std::uint32_t>(bytes[5]) << 16U) |
                              (static_cast<std::uint32_t>(bytes[6]) << 24U);
    const auto disp = static_cast<std::int64_t>(static_cast<std::int32_t>(raw));
    return static_cast<std::uintptr_t>(static_cast<std::int64_t>(instruction_rva) + 7 + disp);
}

// Shared invariants between verified AE 1.11.240.0 and OG 1.10.163.0 executables.
inline constexpr std::array<std::uint8_t, 7>
    shared_ui_helper_start_state{0xC7, 0x41, 0x68, 0x02, 0x00, 0x00, 0x00};
inline constexpr std::array<std::uint8_t, 4> shared_manager_kill_shutdown{0xC6, 0x43, 0x6C, 0x01};
inline constexpr std::array<std::uint8_t, 19> shared_native_process_lock_release{
    0x44,
    0x89,
    0x82,
    0xD8,
    0x01,
    0x00,
    0x00,
    0x0F,
    0xAE,
    0xF0,
    0xF0,
    0x44,
    0x0F,
    0xB1,
    0x82,
    0xDC,
    0x01,
    0x00,
    0x00,
};
inline constexpr std::array<std::uint8_t, 5> shared_rw_read_release{0xF0, 0xFF, 0x49, 0x04, 0xC3};

namespace ae_signatures {

// Verified AE 1.11.240.0 instruction signatures and payload guards. See docs/bindings.md.
inline constexpr std::array<std::uint8_t, 15> registration{
    0x48,
    0x8B,
    0xD1,
    0x48,
    0x8D,
    0x0D,
    0x56,
    0x4E,
    0xC8,
    0x02,
    0xE9,
    0x01,
    0xBB,
    0x00,
    0x00,
};
inline constexpr std::array<std::uint8_t, 59> construction{
    0x48,
    0x8B,
    0x85,
    0x08,
    0x01,
    0x00,
    0x00,
    0xF0,
    0xFF,
    0x40,
    0x28,
    0x4C,
    0x8B,
    0xAD,
    0x00,
    0x01,
    0x00,
    0x00,
    0x4C,
    0x89,
    0x6D,
    0x60,
    0x48,
    0x89,
    0x45,
    0x68,
    0xF0,
    0xFF,
    0x40,
    0x28,
    0x48,
    0x89,
    0x45,
    0x68,
    0x48,
    0x8D,
    0x55,
    0x60,
    0x48,
    0x8D,
    0x44,
    0x24,
    0x58,
    0x48,
    0x8D,
    0x0D,
    0x37,
    0x0C,
    0xC8,
    0x02,
    0x48,
    0x89,
    0x45,
    0x70,
    0xE8,
    0x4E,
    0x76,
    0x00,
    0x00,
};
inline constexpr std::array<std::uint8_t, 18> vats_payload{
    0x48,
    0x39,
    0x42,
    0x08,
    0x0F,
    0x85,
    0x3A,
    0x02,
    0x00,
    0x00,
    0x48,
    0x8B,
    0x42,
    0x10,
    0x83,
    0x78,
    0x18,
    0x00,
};
inline constexpr std::array<std::uint8_t, 12> push_input_context_lock{
    0x48,
    0x8D,
    0x0D,
    0x2E,
    0x04,
    0xD3,
    0x01,
    0xE8,
    0x11,
    0x9D,
    0xFE,
    0xFF,
};
inline constexpr std::array<std::uint8_t, 10> ui_helper_state_check{
    0x83,
    0x79,
    0x68,
    0x00,
    0x0F,
    0x85,
    0xAC,
    0x00,
    0x00,
    0x00,
};
inline constexpr std::array<std::uint8_t, 8>
    manager_static_storage{0x48, 0x8D, 0x3D, 0xF3, 0xCD, 0x6C, 0x02, 0x48};
inline constexpr std::array<std::uint8_t, 7>
    manager_publish_slot{0x48, 0x89, 0x3D, 0xAD, 0xCD, 0x6C, 0x02};
inline constexpr std::array<std::uint8_t, 7>
    manager_init_state{0x44, 0x89, 0x2D, 0x0D, 0xCE, 0x6C, 0x02};
inline constexpr std::array<std::uint8_t, 7>
    manager_init_shutdown{0x40, 0x88, 0x35, 0xFB, 0xCD, 0x6C, 0x02};
inline constexpr std::array<std::uint8_t, 7>
    manager_init_running{0x40, 0x88, 0x35, 0xEC, 0xCD, 0x6C, 0x02};
inline constexpr std::array<std::uint8_t, 8> manager_kill_running_wait{
    0x0F,
    0xB6,
    0x43,
    0x6E,
    0x84,
    0xC0,
    0x74,
    0x14,
};
inline constexpr std::array<std::uint8_t, 7>
    manager_kill_clear_slot{0x48, 0x89, 0x2D, 0x06, 0xC3, 0x6C, 0x02};
inline constexpr std::array<std::uint8_t, 29> process_spin_lock_acquire{
    0x48,
    0x89,
    0x74,
    0x24,
    0x18,
    0x57,
    0x48,
    0x83,
    0xEC,
    0x20,
    0x48,
    0x8B,
    0xF9,
    0xFF,
    0x15,
    0x95,
    0x2A,
    0x16,
    0x02,
    0x8B,
    0xF0,
    0x39,
    0x07,
    0x75,
    0x0F,
    0xF0,
    0xFF,
    0x47,
    0x04,
};
inline constexpr std::array<std::uint8_t, 12> menu_stack_read_lock{
    0x48,
    0x8D,
    0x0D,
    0x75,
    0xA3,
    0x33,
    0x02,
    0xE8,
    0x88,
    0x64,
    0xBD,
    0xFF,
};
inline constexpr std::array<std::uint8_t, 16> rw_try_read_subset{
    0x33,
    0xC0,
    0xBE,
    0x01,
    0x00,
    0x00,
    0x00,
    0xF0,
    0x0F,
    0xB1,
    0x77,
    0x04,
    0x74,
    0x25,
    0x66,
    0x0F,
};

inline constexpr std::array<SignatureCheck, 20> checks{
    {
        {.rva = *register_weapon_fired_rva(GameRuntime::ae_1_11_240), .bytes = registration},
        {.rva = 0x47A1F7U, .bytes = construction},
        {.rva = 0xE5D36EU, .bytes = vats_payload},
        {.rva = 0x166F763U, .bytes = push_input_context_lock},
        {.rva = ae_native_dispatch_profile.helper_rva, .bytes = native_dispatch_helper_guard},
        {.rva = 0xBD50CFU, .bytes = ui_helper_state_check},
        {.rva = 0xBD50D9U, .bytes = shared_ui_helper_start_state},
        {.rva = 0xBD4526U, .bytes = manager_static_storage},
        {.rva = 0xBD453CU, .bytes = manager_publish_slot},
        {.rva = 0xBD4574U, .bytes = manager_init_state},
        {.rva = 0xBD458AU, .bytes = manager_init_shutdown},
        {.rva = 0xBD459BU, .bytes = manager_init_running},
        {.rva = 0xBD4FAAU, .bytes = shared_manager_kill_shutdown},
        {.rva = 0xBD4FB4U, .bytes = manager_kill_running_wait},
        {.rva = 0xBD4FE3U, .bytes = manager_kill_clear_slot},
        {.rva = 0xBD5127U, .bytes = shared_native_process_lock_release},
        {.rva = 0x2DD800U, .bytes = process_spin_lock_acquire},
        {.rva = 0x1A82FECU, .bytes = menu_stack_read_lock},
        {.rva = 0x165953CU, .bytes = rw_try_read_subset},
        {.rva = 0x16596D0U, .bytes = shared_rw_read_release},
    },
};

static_assert(rip_target_rva(0x166F763U, push_input_context_lock) ==
              ae_ui_runtime_layout.context_stack_lock_rva);
static_assert(
    rip_target_rva(0xBD4526U, manager_static_storage) == ae_ui_runtime_layout.static_storage_rva);
static_assert(rip_target_rva(0xBD453CU, manager_publish_slot) ==
              ae_ui_runtime_layout.static_offsets.manager_slot);
static_assert(
    rip_target_rva(0x1A82FECU, menu_stack_read_lock) == ae_ui_runtime_layout.menu_stack_lock_rva);

} // namespace ae_signatures

namespace og_signatures {

// Verified OG 1.10.163.0 instruction signatures and payload guards. See docs/bindings.md.
inline constexpr std::array<std::uint8_t, 15> registration{
    0x48,
    0x8B,
    0xD1,
    0x48,
    0x8D,
    0x0D,
    0x16,
    0x95,
    0x59,
    0x05,
    0xE9,
    0x81,
    0xFF,
    0x00,
    0x00,
};
inline constexpr std::array<std::uint8_t, 33> construction{
    0x48,
    0x89,
    0x7C,
    0x24,
    0x38,
    0xF0,
    0xFF,
    0x47,
    0x28,
    0x4C,
    0x8D,
    0x4C,
    0x24,
    0x48,
    0x4C,
    0x8D,
    0x44,
    0x24,
    0x38,
    0x48,
    0x8D,
    0x54,
    0x24,
    0x28,
    0x48,
    0x8D,
    0x4D,
    0xA8,
    0xE8,
    0xAB,
    0xA4,
    0x54,
    0xFF,
};
inline constexpr std::array<std::uint8_t, 9> construction_send{
    0x48,
    0x8D,
    0x4D,
    0xA8,
    0xE8,
    0x1D,
    0x6E,
    0x54,
    0xFF,
};
inline constexpr std::array<std::uint8_t, 18> vats_payload{
    0x48,
    0x39,
    0x42,
    0x08,
    0x0F,
    0x85,
    0x3D,
    0x02,
    0x00,
    0x00,
    0x48,
    0x8B,
    0x42,
    0x10,
    0x83,
    0x78,
    0x18,
    0x00,
};
inline constexpr std::array<std::uint8_t, 14> push_input_context_lock{
    0x48,
    0x8D,
    0x0D,
    0xB8,
    0x38,
    0x03,
    0x04,
    0x8B,
    0xDA,
    0xE8,
    0xF1,
    0x83,
    0xFE,
    0xFF,
};
inline constexpr std::array<std::uint8_t, 10> ui_helper_state_check{
    0x83,
    0x79,
    0x68,
    0x00,
    0x0F,
    0x85,
    0xA8,
    0x00,
    0x00,
    0x00,
};
inline constexpr std::array<std::uint8_t, 7>
    manager_static_storage{0x48, 0x8D, 0x0D, 0xE1, 0xFA, 0xDA, 0x04};
inline constexpr std::array<std::uint8_t, 7>
    manager_publish_slot{0x48, 0x89, 0x05, 0x9D, 0xFA, 0xDA, 0x04};
inline constexpr std::array<std::uint8_t, 7>
    manager_init_state{0xC7, 0x43, 0x68, 0x00, 0x00, 0x00, 0x00};
inline constexpr std::array<std::uint8_t, 4> manager_init_shutdown{0xC6, 0x43, 0x6C, 0x00};
inline constexpr std::array<std::uint8_t, 4> manager_init_running{0xC6, 0x43, 0x6E, 0x00};
inline constexpr std::array<std::uint8_t, 13> manager_kill_running_wait{
    0x0F,
    0xB6,
    0x43,
    0x6E,
    0x48,
    0x8B,
    0x74,
    0x24,
    0x50,
    0x84,
    0xC0,
    0x74,
    0x10,
};
inline constexpr std::array<std::uint8_t, 7>
    manager_kill_clear_slot{0x48, 0x89, 0x2D, 0xF9, 0xEF, 0xDA, 0x04};
inline constexpr std::array<std::uint8_t, 29> process_spin_lock_acquire{
    0x48,
    0x89,
    0x74,
    0x24,
    0x18,
    0x57,
    0x48,
    0x83,
    0xEC,
    0x20,
    0x48,
    0x8B,
    0xF9,
    0xFF,
    0x15,
    0xDD,
    0x30,
    0xBF,
    0x02,
    0x8B,
    0xF0,
    0x39,
    0x07,
    0x75,
    0x0F,
    0xF0,
    0xFF,
    0x47,
    0x04,
};
inline constexpr std::array<std::uint8_t, 15> menu_stack_read_lock{
    0x48,
    0x8D,
    0x0D,
    0x59,
    0x2E,
    0x53,
    0x04,
    0x4C,
    0x8B,
    0xF2,
    0xE8,
    0x51,
    0xC3,
    0xAC,
    0xFF,
};
inline constexpr std::array<std::uint8_t, 19> rw_try_read_subset{
    0x8B,
    0x53,
    0x04,
    0x81,
    0xE2,
    0xFF,
    0xFF,
    0xFF,
    0x0F,
    0x8B,
    0xC2,
    0x8D,
    0x4A,
    0x01,
    0xF0,
    0x0F,
    0xB1,
    0x4B,
    0x04,
};

inline constexpr std::array<SignatureCheck, 21> checks{
    {
        {.rva = *register_weapon_fired_rva(GameRuntime::og_1_10_163), .bytes = registration},
        {.rva = 0xE03B44U, .bytes = construction},
        {.rva = 0xE03B8AU, .bytes = construction_send},
        {.rva = 0xFE52AEU, .bytes = vats_payload},
        {.rva = 0x1B285B1U, .bytes = push_input_context_lock},
        {.rva = og_native_dispatch_profile.helper_rva, .bytes = native_dispatch_helper_guard},
        {.rva = 0xCBCEAFU, .bytes = ui_helper_state_check},
        {.rva = 0xCBCEB9U, .bytes = shared_ui_helper_start_state},
        {.rva = 0xCBC2D8U, .bytes = manager_static_storage},
        {.rva = 0xCBC2E4U, .bytes = manager_publish_slot},
        {.rva = 0xCBF67CU, .bytes = manager_init_state},
        {.rva = 0xCBF683U, .bytes = manager_init_shutdown},
        {.rva = 0xCBF68EU, .bytes = manager_init_running},
        {.rva = 0xCBCD4EU, .bytes = shared_manager_kill_shutdown},
        {.rva = 0xCBCD58U, .bytes = manager_kill_running_wait},
        {.rva = 0xCBCD88U, .bytes = manager_kill_clear_slot},
        {.rva = 0xCBCF05U, .bytes = shared_native_process_lock_release},
        {.rva = 0x244D0U, .bytes = process_spin_lock_acquire},
        {.rva = 0x2044650U, .bytes = menu_stack_read_lock},
        {.rva = 0x1B10B4FU, .bytes = rw_try_read_subset},
        {.rva = 0x1B10BF0U, .bytes = shared_rw_read_release},
    },
};

static_assert(rip_target_rva(0x1B285B1U, push_input_context_lock) ==
              og_ui_runtime_layout.context_stack_lock_rva);
static_assert(
    rip_target_rva(0xCBC2D8U, manager_static_storage) == og_ui_runtime_layout.static_storage_rva);
static_assert(rip_target_rva(0xCBC2E4U, manager_publish_slot) ==
              og_ui_runtime_layout.static_offsets.manager_slot);
static_assert(
    rip_target_rva(0x2044650U, menu_stack_read_lock) == og_ui_runtime_layout.menu_stack_lock_rva);

} // namespace og_signatures

[[nodiscard]] inline std::span<const SignatureCheck> required_runtime_signatures(
    GameRuntime runtime) noexcept {
    switch (runtime) {
    case GameRuntime::og_1_10_163:
        return og_signatures::checks;
    case GameRuntime::ae_1_11_240:
        return ae_signatures::checks;
    }
    return {};
}

} // namespace fallout4_adapter::native::detail
