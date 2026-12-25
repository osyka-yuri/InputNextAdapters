#pragma once

#include <fallout_gamebryo/model.hpp>
#include <inputnext_adapters/body_program.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>

namespace fallout_gamebryo {
enum class NativeSignalKind : std::uint8_t {
    dry_fire,
    melee_swing,
    thrown,
    hit_received,
    item_equipped,
    lockpick_broken,
    terminal_hack_failed,
    vats_select,
    vats_accept,
};

struct HitForms {
    std::uint32_t source{};
    std::uint32_t target{};
    std::uint32_t weapon{};
    WeaponClass weapon_class{WeaponClass::none};
};

struct ReactionState {
    std::uint8_t knocked_state{};
    std::int32_t animation_action{};
};

struct NativeSignal {
    MonoTime at{MonoTime::duration::zero()};
    std::uint64_t epoch{};
    std::uint64_t frame{};
    Mode mode{Mode::unavailable};
    Menu menu{Menu::none};
    NativeSignalKind kind{NativeSignalKind::dry_fire};
    std::uint32_t source{};
    std::uint32_t target{};
    std::uint32_t form{};
    std::uintptr_t hit_reference{};
    WeaponClass weapon_class{WeaponClass::none};
    HitOutcome hit_outcome{HitOutcome::ordinary};
    bool automatic{};
    bool confirmed_damage{};
    bool explosion_damage{};
};

// Fallout 3 and ShowOff use the same IDs for the original progress, lock and aid statistics.
[[nodiscard]] std::optional<EventKind> common_stat_kind(std::uint32_t id) noexcept;

// Each adapter validates its event source and correlates discharges before creating events.
class SignalReducer final {
public:
    template <typename Signal>
    [[nodiscard]] Event make_event(const Signal& signal, EventKind kind) noexcept {
        Event event{.at = signal.at,
            .epoch = signal.epoch,
            .frame = signal.frame,
            .mode = signal.mode,
            .menu = signal.menu,
            .kind = kind,
            .source = signal.source,
            .target = signal.target,
            .weapon = signal.form,
            .weapon_class = signal.weapon_class,
            .automatic = signal.automatic};
        if constexpr (std::is_same_v<Signal, NativeSignal>) {
            event.hit_outcome = signal.hit_outcome;
            event.confirmed_damage = signal.confirmed_damage;
        }
        event.action = next_action_++;
        return event;
    }

    template <typename Signal>
    [[nodiscard]] std::optional<Event> translate_stat(const Signal& signal,
        std::optional<EventKind> kind) noexcept {
        if (!kind || signal.delta <= 0) {
            return std::nullopt;
        }
        if ((*kind == EventKind::pick_lock || *kind == EventKind::terminal_success) &&
            signal.delta != 1) {
            return std::nullopt;
        }
        const bool allowed = *kind == EventKind::progress
                                 ? signal.mode == Mode::gameplay
                                 : signal.mode == Mode::menu && menu_allows(signal.menu, *kind);
        return allowed ? std::optional{make_event(signal, *kind)} : std::nullopt;
    }

    [[nodiscard]] std::optional<Event> translate_action(const NativeSignal& signal) noexcept;
    [[nodiscard]] std::optional<Event> translate_hit(const NativeSignal& signal,
        std::uint32_t player) noexcept;

private:
    struct HitIdentity {
        std::uintptr_t reference{};
        std::uint32_t source{};
        std::uint32_t target{};
        std::uint64_t frame{};
        bool explosion{};
    };

    struct BlastIdentity {
        MonoTime at;
        std::uintptr_t reference{};
    };

    [[nodiscard]] std::optional<Event>
    make_menu_event(const NativeSignal& signal, EventKind kind, std::uint32_t reference) noexcept;
    [[nodiscard]] bool repeated_hit(const NativeSignal& signal) noexcept;
    [[nodiscard]] bool repeated_player_blast(const NativeSignal& signal) noexcept;

    std::uint64_t next_action_{1};
    std::array<HitIdentity, 32> recent_hits_{};
    std::array<BlastIdentity, 32> recent_player_blasts_{};
    std::size_t next_hit_identity_{};
    std::size_t next_blast_identity_{};
};
} // namespace fallout_gamebryo
