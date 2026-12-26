#pragma once

#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace fallout_new_vegas {
using fallout_gamebryo::NativeSignal;
using fallout_gamebryo::NativeSignalKind;

enum class GameSignalKind : std::uint8_t {
    fire_weapon,
    projectile_create,
    misc_stat_change,
    terminal_hacked,
};

struct GameSignal {
    fallout_gamebryo::MonoTime at{fallout_gamebryo::MonoTime::duration::zero()};
    std::uint64_t epoch{};
    std::uint64_t frame{};
    fallout_gamebryo::Mode mode{fallout_gamebryo::Mode::unavailable};
    fallout_gamebryo::Menu menu{fallout_gamebryo::Menu::none};
    GameSignalKind kind{GameSignalKind::fire_weapon};
    std::uint32_t source{};
    std::uint32_t target{};
    std::uint32_t form{};
    std::uint32_t projectile{};
    fallout_gamebryo::WeaponClass weapon_class{fallout_gamebryo::WeaponClass::none};
    std::uint32_t detail{};
    std::int32_t delta{};
    std::uint8_t projectiles_per_shot{1};
    bool automatic{};
};

class SignalTranslator final {
public:
    void reset(std::uint64_t epoch) noexcept;
    void advance(fallout_gamebryo::MonoTime now) noexcept;
    void cancel_pending_shots() noexcept;
    [[nodiscard]] std::optional<fallout_gamebryo::Event> translate(const NativeSignal& signal,
        std::uint32_t player) noexcept;
    [[nodiscard]] std::optional<fallout_gamebryo::Event> translate(const GameSignal& signal,
        std::uint32_t player) noexcept;

private:
    struct PendingFire {
        GameSignal signal;
        unsigned int remaining{};
        bool emitted{};
    };

    struct ProjectileIdentity {
        fallout_gamebryo::MonoTime at;
        std::uint32_t reference{};
    };

    [[nodiscard]] std::optional<fallout_gamebryo::Event> translate_discharge(
        const GameSignal& signal) noexcept;
    [[nodiscard]] std::optional<fallout_gamebryo::Event> match_fire(
        const GameSignal& fire) noexcept;
    [[nodiscard]] std::optional<fallout_gamebryo::Event> match_projectile(
        const GameSignal& projectile) noexcept;
    [[nodiscard]] bool repeated_projectile(const GameSignal& signal) noexcept;
    void expire(fallout_gamebryo::MonoTime now) noexcept;

    std::uint64_t epoch_{};
    fallout_gamebryo::SignalReducer events_;
    std::array<std::optional<PendingFire>, fallout_gamebryo::event_capacity> pending_fires_{};
    std::array<std::optional<GameSignal>, fallout_gamebryo::event_capacity> pending_projectiles_{};
    std::array<ProjectileIdentity, fallout_gamebryo::event_capacity> recent_projectiles_{};
    std::size_t next_projectile_identity_{};
};
} // namespace fallout_new_vegas
