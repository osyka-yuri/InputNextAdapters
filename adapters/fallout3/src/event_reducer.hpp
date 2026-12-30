#pragma once

#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <cstdint>
#include <optional>

namespace fallout3_adapter {
using fallout_gamebryo::NativeSignal;
using fallout_gamebryo::NativeSignalKind;

enum class GameSignalKind : std::uint8_t {
    fire_weapon,
    ammo_spent,
    misc_stat_change,
    repair_item,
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
    fallout_gamebryo::WeaponClass weapon_class{fallout_gamebryo::WeaponClass::none};
    std::uint32_t detail{};
    std::int32_t delta{};
    bool automatic{};
    bool has_ammo_tracking{};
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
        fallout_gamebryo::MonoTime at;
        std::uint64_t frame{};
        std::uint32_t weapon{};
        fallout_gamebryo::Mode mode{fallout_gamebryo::Mode::unavailable};
    };

    [[nodiscard]] std::optional<fallout_gamebryo::Event> translate_discharge(
        const GameSignal& signal) noexcept;

    std::uint64_t epoch_{};
    fallout_gamebryo::SignalReducer events_;
    std::optional<PendingFire> pending_fire_;
};
} // namespace fallout3_adapter
