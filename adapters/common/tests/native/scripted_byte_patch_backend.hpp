#pragma once

#include "common/native/byte_patch.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace inputnext::adapters::native::testing {

template <std::size_t Capacity>
[[nodiscard]] constexpr std::array<std::uint32_t, Capacity> uniform_protection(
    std::uint32_t value) noexcept {
    std::array<std::uint32_t, Capacity> values{};
    values.fill(value);
    return values;
}

template <std::size_t Capacity, std::size_t ScriptCapacity = 8U>
struct ScriptedBytePatchBackend final {
    std::vector<std::byte>* memory{};
    std::uintptr_t base_address{};
    std::array<std::optional<BytePatchResult>, ScriptCapacity> scripted_results{};
    std::array<BytePatchRequest, ScriptCapacity> write_log{};
    std::size_t write_calls{};
    std::size_t read_calls{};
    std::array<std::uint32_t, Capacity> active_protection{uniform_protection<Capacity>(0x20U)};
    std::array<std::uint32_t, Capacity> saved_protection{};
    std::array<bool, Capacity> has_saved_protection{};
    bool fail_all_reads{};
    bool allow_writes{true};

    [[nodiscard]] bool can_write_targets(std::span<const BytePatchTarget> targets) const noexcept {
        return allow_writes && targets.size() <= Capacity;
    }

    [[nodiscard]] std::optional<std::byte> read_byte(std::uintptr_t address) noexcept {
        ++read_calls;
        if (fail_all_reads || !memory || address < base_address) {
            return std::nullopt;
        }
        const auto offset = address - base_address;
        if (offset >= memory->size()) {
            return std::nullopt;
        }
        return (*memory)[offset];
    }

    [[nodiscard]] BytePatchResult write_byte(BytePatchRequest request) noexcept {
        const auto call_index = write_calls++;
        if (call_index < write_log.size()) {
            write_log[call_index] = request;
        }
        constexpr BytePatchResult default_success{
            .written = true,
            .cache_flushed = true,
            .protection_restored = true,
        };
        const auto outcome = (call_index < scripted_results.size())
                                 ? scripted_results[call_index].value_or(default_success)
                                 : default_success;
        if (!memory || request.site_index >= Capacity || request.address < base_address) {
            return {};
        }
        const auto offset = request.address - base_address;
        if (offset >= memory->size()) {
            return {};
        }
        if (!has_saved_protection[request.site_index]) {
            saved_protection[request.site_index] = active_protection[request.site_index];
            has_saved_protection[request.site_index] = true;
        }
        active_protection[request.site_index] = 0x40U; // simulated PAGE_EXECUTE_READWRITE
        if (outcome.written) {
            (*memory)[offset] = request.value;
        }
        if (outcome.protection_restored) {
            active_protection[request.site_index] = saved_protection[request.site_index];
        }
        return outcome;
    }
};

} // namespace inputnext::adapters::native::testing
