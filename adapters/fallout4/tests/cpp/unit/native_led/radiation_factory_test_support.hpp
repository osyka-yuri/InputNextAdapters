#pragma once

#include "common/native/pe_image.hpp"
#include "native/radiation_factory.hpp"
#include "native/runtime_profile.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace fallout4_adapter::native::tests {

struct RipSlotFixup {
    std::size_t disp_offset{};
    std::uint32_t base_rva{};
    std::uint32_t next_ip_offset{};
    std::uint32_t target_rva{};
};

struct TestRipDisplacementSite {
    std::uint32_t disp_offset{};
    std::uint32_t next_ip_offset{};
};

struct RadiationImageLayout {
    std::uint32_t factory_rva{0x100U};
    std::uint32_t ctor_rva{0x180U};
    std::uint32_t register_rva{0x240U};
    std::uint32_t vfn_rva{0x2C0U};
    std::uint32_t slot_rva{0x410U};
    std::uint32_t storage_rva{0x480U};
    std::uint32_t intermediate_td_rva{0x520U};
    std::uint32_t final_td_rva{0x580U};
    std::uint32_t intermediate_vtable_rva{0x788U};
    std::uint32_t final_vtable_rva{0x7B8U};
    std::uint32_t intermediate_col_rva{0x7E0U};
    std::uint32_t final_col_rva{0x800U};
};

struct RttiVtableFixtureSpec {
    std::uint32_t vtable_rva{};
    std::uint32_t col_rva{};
    std::uint32_t td_rva{};
    std::uint32_t vfn_rva{};
    std::string_view rtti_name;
};

void check(bool condition, const char* message);

void write_disp32(std::span<std::byte> code, const RipSlotFixup& fixup);

[[nodiscard]] bool test_rip_target_equals(std::span<const std::byte> code,
    TestRipDisplacementSite site,
    std::uint32_t expected_rva) noexcept;

[[nodiscard]] std::array<inputnext::adapters::native::ImageSectionRange, 3>
radiation_test_sections() noexcept;

[[nodiscard]] std::array<inputnext::adapters::native::ImageSectionRange, 3>
radiation_vm_sections() noexcept;

[[nodiscard]] RadiationImageLayout make_vm_radiation_layout(GameRuntime runtime) noexcept;

[[nodiscard]] RadiationFactoryBinding make_factory_binding(
    const RadiationImageLayout& layout) noexcept;

[[nodiscard]] std::optional<RadiationFactoryTargets> inspect_synthetic_radiation_factory(
    const std::span<const std::byte>& image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    RadiationFactoryBinding binding,
    GameRuntime runtime) noexcept;

[[nodiscard]] bool valid_synthetic_radiation_factory(const std::span<const std::byte>& image_bytes,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    RadiationFactoryBinding binding,
    GameRuntime runtime) noexcept;

void write_rtti_vtable(std::span<std::byte> image, const RttiVtableFixtureSpec& spec);

void write_radiation_image(GameRuntime runtime,
    std::span<std::byte> image,
    const RadiationImageLayout& layout = {});

[[nodiscard]] std::vector<std::byte> build_radiation_image(GameRuntime runtime,
    const RadiationImageLayout& layout = {});

template <class Mutate>
[[nodiscard]] std::vector<std::byte>
mutate_radiation_image(GameRuntime runtime, const RadiationImageLayout& layout, Mutate&& mutate) {
    auto image = build_radiation_image(runtime, layout);
    std::forward<Mutate>(mutate)(image);
    return image;
}

} // namespace fallout4_adapter::native::tests
