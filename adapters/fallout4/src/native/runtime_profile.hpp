#pragma once

#include <atomic>
#include <concepts>
#include <cstdint>
#include <optional>
#include <string_view>

namespace fallout4_adapter::native {

enum class GameRuntime : std::uint8_t {
    og_1_10_163,
    ae_1_11_240,
};

struct RuntimeVersionTuple {
    std::uint16_t major{};
    std::uint16_t minor{};
    std::uint16_t patch{};
    std::uint16_t build{};

    [[nodiscard]] constexpr bool operator==(const RuntimeVersionTuple&) const noexcept = default;
};

template <class Version>
concept VersionPartsLike = requires(const Version& version) {
    { version.major() } -> std::convertible_to<std::uint16_t>;
    { version.minor() } -> std::convertible_to<std::uint16_t>;
    { version.patch() } -> std::convertible_to<std::uint16_t>;
    { version.build() } -> std::convertible_to<std::uint16_t>;
};

template <VersionPartsLike Version>
[[nodiscard]] constexpr RuntimeVersionTuple to_runtime_version_tuple(
    const Version& version) noexcept {
    return RuntimeVersionTuple{
        .major = static_cast<std::uint16_t>(version.major()),
        .minor = static_cast<std::uint16_t>(version.minor()),
        .patch = static_cast<std::uint16_t>(version.patch()),
        .build = static_cast<std::uint16_t>(version.build()),
    };
}

[[nodiscard]] constexpr RuntimeVersionTuple runtime_version_tuple(GameRuntime runtime) noexcept {
    switch (runtime) {
    case GameRuntime::og_1_10_163:
        return RuntimeVersionTuple{.major = 1U, .minor = 10U, .patch = 163U, .build = 0U};
    case GameRuntime::ae_1_11_240:
        return RuntimeVersionTuple{.major = 1U, .minor = 11U, .patch = 240U, .build = 0U};
    }
    return {};
}

[[nodiscard]] constexpr std::string_view runtime_display_name(GameRuntime runtime) noexcept {
    switch (runtime) {
    case GameRuntime::og_1_10_163:
        return "1.10.163.0";
    case GameRuntime::ae_1_11_240:
        return "1.11.240.0";
    }
    return "unknown";
}

[[nodiscard]] constexpr std::optional<GameRuntime> classify_game_runtime(
    RuntimeVersionTuple runtime) noexcept {
    if (runtime == runtime_version_tuple(GameRuntime::og_1_10_163)) {
        return GameRuntime::og_1_10_163;
    }
    if (runtime == runtime_version_tuple(GameRuntime::ae_1_11_240)) {
        return GameRuntime::ae_1_11_240;
    }
    return std::nullopt;
}

static_assert(classify_game_runtime(runtime_version_tuple(GameRuntime::og_1_10_163)) ==
              GameRuntime::og_1_10_163);
static_assert(classify_game_runtime(runtime_version_tuple(GameRuntime::ae_1_11_240)) ==
              GameRuntime::ae_1_11_240);

[[nodiscard]] constexpr bool supported_f4se_version(GameRuntime runtime,
    RuntimeVersionTuple f4se) noexcept {
    switch (runtime) {
    case GameRuntime::og_1_10_163:
        // F4SE::Init uses GetPluginInfo and the adapter uses TrampolineInterface (both 0.6.22+);
        // 0.7.0+ belongs to the post-NG plugin ABI generation.
        return f4se.major == 0U && f4se.minor == 6U && f4se.patch >= 22U;
    case GameRuntime::ae_1_11_240:
        // AE 1.11.240 support and current 0.7 interface contracts start at F4SE 0.7.9 within 0.7.x.
        return f4se.major == 0U && f4se.minor == 7U && f4se.patch >= 9U;
    }
    return false;
}

struct HostVersionPair {
    RuntimeVersionTuple runtime{};
    RuntimeVersionTuple f4se{};
};

struct HostInterfaceVersions {
    RuntimeVersionTuple runtime{};
    RuntimeVersionTuple f4se{};
    std::uint32_t messaging{};
    std::uint32_t trampoline{};
};

[[nodiscard]] constexpr bool supported_preinit_runtime(const HostVersionPair& host) noexcept {
    const auto classified = classify_game_runtime(host.runtime);
    return classified.has_value() && supported_f4se_version(*classified, host.f4se);
}

[[nodiscard]] constexpr bool supported_runtime_interfaces(
    const HostInterfaceVersions& host) noexcept {
    return supported_preinit_runtime(HostVersionPair{.runtime = host.runtime, .f4se = host.f4se}) &&
           host.messaging == 1U && host.trampoline == 1U;
}

template <VersionPartsLike Version>
[[nodiscard]] constexpr bool supported_f4se_host(const Version& runtime,
    const Version& f4se,
    std::uint32_t messaging_interface,
    std::uint32_t trampoline_interface) noexcept {
    return supported_runtime_interfaces(HostInterfaceVersions{
        .runtime = to_runtime_version_tuple(runtime),
        .f4se = to_runtime_version_tuple(f4se),
        .messaging = messaging_interface,
        .trampoline = trampoline_interface,
    });
}

inline std::atomic<std::uint8_t>& active_runtime_slot() noexcept {
    static std::atomic<std::uint8_t> slot{0U};
    return slot;
}

inline bool latch_active_game_runtime(GameRuntime runtime) noexcept {
    const auto encoded = static_cast<std::uint8_t>(static_cast<std::uint8_t>(runtime) + 1U);
    std::uint8_t expected = 0U;
    if (active_runtime_slot().compare_exchange_strong(expected,
            encoded,
            std::memory_order_acq_rel)) {
        return true;
    }
    return expected == encoded;
}

[[nodiscard]] inline std::optional<GameRuntime> active_game_runtime() noexcept {
    switch (active_runtime_slot().load(std::memory_order_acquire)) {
    case 1U:
        return GameRuntime::og_1_10_163;
    case 2U:
        return GameRuntime::ae_1_11_240;
    default:
        return std::nullopt;
    }
}

} // namespace fallout4_adapter::native
