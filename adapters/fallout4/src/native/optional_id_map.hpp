#pragma once

#include "common/native/pe_image.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace fallout4_adapter::native {
struct OptionalIdMapping {
    std::uint64_t id{};
    std::uint64_t offset{};
};

struct OptionalAddressRequest {
    std::uint64_t id{};
    std::uint32_t width{};
    inputnext::adapters::native::PeAddressKind kind{
        inputnext::adapters::native::PeAddressKind::code};
};

template <std::size_t Count>
struct OptionalAddressResult {
    std::array<std::uint32_t, Count> rvas{};
    std::array<bool, Count> available{};
};

template <std::size_t Count, class MappingRange>
[[nodiscard]] OptionalAddressResult<Count> resolve_optional_addresses(const MappingRange& mappings,
    std::span<const inputnext::adapters::native::ImageSectionRange> sections,
    std::uint32_t image_size,
    const std::array<OptionalAddressRequest, Count>& requests,
    const inputnext::adapters::native::PeMemoryAccess& memory) noexcept {
    OptionalAddressResult<Count> result{};
    if (memory.accessible == nullptr) {
        return result;
    }
    std::array<bool, Count> found{};
    // Iterate the public inverse-table view once. Missing optional IDs remain unavailable without
    // triggering fatal IDDB::offset() termination.
    for (const auto& mapping : mappings) {
        for (std::size_t index = 0; index < Count; ++index) {
            if (!found[index] && mapping.id == requests[index].id && mapping.offset <= UINT32_MAX) {
                result.rvas[index] = static_cast<std::uint32_t>(mapping.offset);
                found[index] = true;
            }
        }
    }
    for (std::size_t index = 0; index < Count; ++index) {
        result.available[index] = found[index] &&
                                  inputnext::adapters::native::section_contains_rva(sections,
                                      image_size,
                                      result.rvas[index],
                                      requests[index].width,
                                      requests[index].kind) &&
                                  memory.accessible(memory.context,
                                      {.rva = result.rvas[index], .size = requests[index].width},
                                      requests[index].kind);
    }
    return result;
}

template <class Value>
[[nodiscard]] inline const Value* aligned_image_slot(std::span<const std::byte> image_bytes,
    std::uint32_t rva) noexcept {
    if (rva > image_bytes.size() || sizeof(Value) > image_bytes.size() - rva) {
        return nullptr;
    }
    const auto* const address = image_bytes.data() + rva;
    if ((reinterpret_cast<std::uintptr_t>(address) % alignof(Value)) != 0U) {
        return nullptr;
    }
    return reinterpret_cast<const Value*>(address);
}
} // namespace fallout4_adapter::native
