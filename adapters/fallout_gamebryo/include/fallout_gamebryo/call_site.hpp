#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace fallout_gamebryo {

struct CallSite {
    std::uintptr_t start{};
    std::size_t call_offset{};
    std::uintptr_t target{};
    std::span<const std::uint8_t> expected;
};

[[nodiscard]] constexpr bool valid_call_site(const CallSite& site) noexcept {
    return site.call_offset <= site.expected.size() &&
           site.expected.size() - site.call_offset >= 5U &&
           site.expected[site.call_offset] == 0xE8U;
}

[[nodiscard]] constexpr std::int32_t relative_call_offset(std::uintptr_t return_address,
    std::uintptr_t target) noexcept {
    // x86 E8 rel32 adds a signed displacement modulo 2^32, so every 32-bit target is reachable.
    const auto displacement =
        static_cast<std::uint32_t>(target) - static_cast<std::uint32_t>(return_address);
    return std::bit_cast<std::int32_t>(displacement);
}

[[nodiscard]] inline bool matches_call_site(const CallSite& site,
    std::span<const std::uint8_t> actual,
    std::uintptr_t expected_target) noexcept {
    if (!valid_call_site(site) || actual.size() != site.expected.size()) {
        return false;
    }
    for (std::size_t index = 0U; index < actual.size(); ++index) {
        if (index >= site.call_offset + 1U && index < site.call_offset + 5U) {
            continue;
        }
        if (actual[index] != site.expected[index]) {
            return false;
        }
    }
    std::int32_t relative{};
    std::memcpy(&relative, actual.data() + site.call_offset + 1U, sizeof(relative));
    const auto return_address = static_cast<std::uint32_t>(site.start + site.call_offset + 5U);
    const auto resolved_target = return_address + static_cast<std::uint32_t>(relative);
    return resolved_target == static_cast<std::uint32_t>(expected_target);
}

} // namespace fallout_gamebryo
