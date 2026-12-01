#pragma once

#include "native/observation.hpp"
#include "native/runtime_profile.hpp"

#include <RE/B/BSSpinLock.h>
#include <RE/C/ControlMap.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace fallout4_adapter::native {
inline constexpr std::size_t ui_capture_max_menu_entries = max_menu_entries;
inline constexpr std::size_t ui_capture_max_context_entries = max_context_entries;
inline constexpr std::size_t ui_capture_max_mapping_entries = max_mapped_entries;

struct UiMappedKeys {
    std::uint32_t attack{invalid_mapped_key};
    std::uint32_t aim{invalid_mapped_key};
    bool valid{};
};

struct UiMappingValue {
    const char* event_name{};
    std::int32_t input_key{};
};

[[nodiscard]] constexpr bool ui_scalar_counts_valid(std::size_t context_count,
    std::size_t menu_count,
    std::size_t mapping_count) noexcept {
    return context_count != 0 && context_count <= ui_capture_max_context_entries &&
           menu_count <= ui_capture_max_menu_entries &&
           mapping_count <= ui_capture_max_mapping_entries;
}

template <class GetMapping>
[[nodiscard]] UiMappedKeys select_ui_mapped_keys(std::size_t mapping_count,
    const char* attack_name,
    const char* aim_name,
    GetMapping get_mapping) noexcept {
    UiMappedKeys result{};
    if (mapping_count > ui_capture_max_mapping_entries || !attack_name || !aim_name) {
        return result;
    }

    result.valid = true;
    bool found_attack{};
    bool found_aim{};
    for (std::size_t index = 0; index < mapping_count; ++index) {
        const auto mapping = get_mapping(index);
        if (!found_attack && mapping.event_name == attack_name) {
            result.attack = mapping.input_key < 0 ? invalid_mapped_key
                                                  : static_cast<std::uint32_t>(mapping.input_key);
            found_attack = true;
        } else if (!found_aim && mapping.event_name == aim_name) {
            result.aim = mapping.input_key < 0 ? invalid_mapped_key
                                               : static_cast<std::uint32_t>(mapping.input_key);
            found_aim = true;
        }
        if (found_attack && found_aim) {
            break;
        }
    }
    return result;
}

struct UiStaticOffsets {
    std::uintptr_t manager_slot{};
    std::uintptr_t state{};
    std::uintptr_t shutdown{};
    std::uintptr_t running{};
};

inline constexpr std::size_t ui_static_storage_size = 0x70;
inline constexpr std::uintptr_t ui_static_state_offset = 0x68U;
inline constexpr std::uintptr_t ui_static_shutdown_offset = 0x6CU;
inline constexpr std::uintptr_t ui_static_running_offset = 0x6EU;

struct UiRuntimeLayout {
    UiStaticOffsets static_offsets{};
    std::uintptr_t static_storage_rva{};
    std::uintptr_t menu_stack_lock_rva{};
    std::uintptr_t context_stack_lock_rva{};
};

struct UiRuntimeLayoutSeed {
    std::uintptr_t manager_slot_rva{};
    std::uintptr_t static_storage_rva{};
    std::uintptr_t menu_stack_lock_rva{};
    std::uintptr_t context_stack_lock_rva{};
};

[[nodiscard]] consteval UiRuntimeLayout make_ui_runtime_layout(UiRuntimeLayoutSeed seed) noexcept {
    return UiRuntimeLayout{
        .static_offsets =
            UiStaticOffsets{
                .manager_slot = seed.manager_slot_rva,
                .state = seed.static_storage_rva + ui_static_state_offset,
                .shutdown = seed.static_storage_rva + ui_static_shutdown_offset,
                .running = seed.static_storage_rva + ui_static_running_offset,
            },
        .static_storage_rva = seed.static_storage_rva,
        .menu_stack_lock_rva = seed.menu_stack_lock_rva,
        .context_stack_lock_rva = seed.context_stack_lock_rva,
    };
}

inline constexpr UiRuntimeLayout ae_ui_runtime_layout = make_ui_runtime_layout({
    .manager_slot_rva = 0x32A12F0U,
    .static_storage_rva = 0x32A1320U,
    .menu_stack_lock_rva = 0x3DBD368U,
    .context_stack_lock_rva = 0x339FB98U,
});

inline constexpr UiRuntimeLayout og_ui_runtime_layout = make_ui_runtime_layout({
    .manager_slot_rva = 0x5A6BD88U,
    .static_storage_rva = 0x5A6BDC0U,
    .menu_stack_lock_rva = 0x65774B0U,
    .context_stack_lock_rva = 0x5B5BE70U,
});

[[nodiscard]] constexpr const UiRuntimeLayout* ui_runtime_layout(GameRuntime runtime) noexcept {
    switch (runtime) {
    case GameRuntime::og_1_10_163:
        return &og_ui_runtime_layout;
    case GameRuntime::ae_1_11_240:
        return &ae_ui_runtime_layout;
    }
    return nullptr;
}

[[nodiscard]] consteval bool valid_ui_runtime_layout(const UiRuntimeLayout& layout) noexcept {
    return layout.static_storage_rva + ui_static_state_offset == layout.static_offsets.state &&
           layout.static_storage_rva + ui_static_shutdown_offset ==
               layout.static_offsets.shutdown &&
           layout.static_storage_rva + ui_static_running_offset == layout.static_offsets.running &&
           layout.static_offsets.state + sizeof(std::uint32_t) <=
               layout.static_storage_rva + ui_static_storage_size &&
           layout.static_offsets.shutdown + sizeof(std::uint8_t) <=
               layout.static_storage_rva + ui_static_storage_size &&
           layout.static_offsets.running + sizeof(std::uint8_t) <=
               layout.static_storage_rva + ui_static_storage_size;
}

static_assert(valid_ui_runtime_layout(ae_ui_runtime_layout));
static_assert(valid_ui_runtime_layout(og_ui_runtime_layout));

struct UiStaticFields {
    std::uintptr_t manager_slot{};
    std::uint32_t state{};
    std::uint8_t shutdown{};
    std::uint8_t running{};
};

using SeededOriginal = std::uint64_t (*)(std::uint8_t original_cl, std::uint64_t entry_rax);

enum class OwnerPhaseAdmission : std::uint8_t { ready, deferred, retired };

struct OwnerPhaseFacts {
    std::uint64_t generation{};
    std::uint64_t in_flight{};
    bool closed{};
    bool static_fields_eligible{};
};

template <class Operations>
[[nodiscard]] OwnerPhaseAdmission admit_owner_phase(Operations& operations,
    std::uint64_t expected_generation) noexcept {
    if (expected_generation == 0) {
        return OwnerPhaseAdmission::retired;
    }
    if (!operations.try_gate()) {
        return OwnerPhaseAdmission::deferred;
    }

    const auto facts = operations.read_facts();
    operations.release_gate();
    if (facts.closed || facts.generation == 0 || facts.generation != expected_generation) {
        return OwnerPhaseAdmission::retired;
    }
    if (facts.in_flight != 0 || !facts.static_fields_eligible) {
        return OwnerPhaseAdmission::deferred;
    }
    return OwnerPhaseAdmission::ready;
}

enum class UiCaptureFence : std::uint8_t {
    process_messages,
    transition_gate,
    menu_stack,
    input_context
};

template <class Operations, class Copy>
[[nodiscard]] bool with_ui_capture_fences(Operations& operations, Copy&& copy) noexcept {
    constexpr std::array fences{
        UiCaptureFence::process_messages,
        UiCaptureFence::transition_gate,
        UiCaptureFence::menu_stack,
        UiCaptureFence::input_context,
    };
    std::size_t acquired{};
    bool copied{};
    for (const auto fence : fences) {
        if (!operations.try_acquire(fence)) {
            break;
        }
        ++acquired;
    }
    if (acquired == fences.size()) {
        if (operations.eligible()) {
            copied = std::forward<Copy>(copy)();
        }
    }
    while (acquired != 0) {
        --acquired;
        operations.release(fences[acquired]);
    }
    return copied;
}

[[nodiscard]] std::uint64_t ui_transition_generation() noexcept;
void disable_ui_capture() noexcept;
[[nodiscard]] OwnerPhaseAdmission owner_phase_admission(std::uint64_t expected_generation) noexcept;
[[nodiscard]] UiScalarSnapshot capture_ui_scalars(std::uint64_t expected_generation) noexcept;

using RemapOriginal = bool (*)(RE::ControlMap*,
    const RE::BSFixedString&,
    RE::INPUT_DEVICE,
    std::int32_t);

[[nodiscard]] bool publish_ui_capture_originals(SeededOriginal helper,
    RemapOriginal remap) noexcept;
[[nodiscard]] std::uint64_t ui_transition_interceptor(std::uint8_t original_cl,
    std::uint64_t entry_rax);
[[nodiscard]] bool remap_button_interceptor(RE::ControlMap* control_map,
    const RE::BSFixedString& event_name,
    RE::INPUT_DEVICE device,
    std::int32_t button);

[[nodiscard]] bool try_process_lock(RE::BSSpinLock* lock, std::uint32_t thread_id) noexcept;
void release_process_lock(RE::BSSpinLock* lock,
    std::uint32_t expected_thread_id,
    void (*on_failure)() noexcept = nullptr) noexcept;
[[nodiscard]] bool try_read_count(volatile std::uint32_t* count) noexcept;
void release_read_count(volatile std::uint32_t* count,
    void (*on_failure)() noexcept = nullptr) noexcept;
[[nodiscard]] bool project_ui_static_fields(std::span<const std::byte> image,
    UiStaticOffsets offsets,
    UiStaticFields& fields) noexcept;
[[nodiscard]] bool ui_static_fields_eligible(std::uintptr_t image,
    const UiStaticFields& fields,
    std::uintptr_t static_storage_rva) noexcept;
[[nodiscard]] bool capture_eligible(std::uintptr_t image,
    const UiStaticFields& fields,
    std::uint64_t expected_generation,
    std::uint64_t current_generation,
    std::uint64_t in_flight,
    bool closed,
    std::uintptr_t static_storage_rva) noexcept;
} // namespace fallout4_adapter::native
