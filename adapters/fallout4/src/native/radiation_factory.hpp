#pragma once

#include "common/native/pe_image.hpp"
#include "native/runtime_profile.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace fallout4_adapter::native {

inline constexpr std::uint32_t ae_radiation_factory_expected_size = 0xC7U;
inline constexpr std::uint32_t og_radiation_factory_expected_size = 0x29U;
inline constexpr std::uint32_t radiation_register_sink_min_bytes = 5U;

/// Resolved Address Library entry points for the lazy CurrentRadiationSourceCount source.
struct RadiationFactoryBinding {
    std::uint32_t factory_rva{};
    std::uint32_t source_slot_rva{};
    std::uint32_t register_sink_rva{};
};

/// Validated static storage and entry targets owned by the radiation event source factory.
struct RadiationFactoryTargets {
    std::uint32_t storage_rva{};
    std::uint32_t target_code_rva{};
    std::uint32_t register_sink_rva{};
    std::uint32_t final_vtable_rva{};
};

/// Validates the OS-mapped radiation source factory and its static storage/RTTI/target invariants.
[[nodiscard]] std::optional<RadiationFactoryTargets> inspect_radiation_source_factory(
    std::span<const std::byte> image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    RadiationFactoryBinding binding,
    GameRuntime runtime,
    const inputnext::adapters::native::PeMemoryAccess& memory) noexcept;

} // namespace fallout4_adapter::native
