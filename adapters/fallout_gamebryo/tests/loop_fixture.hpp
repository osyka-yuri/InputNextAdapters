#pragma once

#include <fallout_gamebryo/game_loop.hpp>
#include <fallout_gamebryo/game_sample.hpp>
#include <fallout_gamebryo/model.hpp>
#include <fallout_gamebryo/observation.hpp>
#include <fallout_gamebryo/settings.hpp>
#include <fallout_gamebryo/signals.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace fallout_gamebryo::test {
inline constexpr std::uint32_t player = 0x14U;
inline constexpr std::uint32_t rifle = 0x123U;
inline constexpr NativeSignal dry_fire{.kind = NativeSignalKind::dry_fire,
    .source = player,
    .form = rifle,
    .weapon_class = WeaponClass::rifle};

inline GameSample gameplay(ObservationFacts facts) noexcept {
    facts.player = player;
    facts.mode = Mode::gameplay;
    facts.health_current = 60.F;
    facts.health_maximum = 100.F;
    facts.weapon = {.id = rifle, .kind = WeaponClass::rifle, .loaded_ammo = 5U, .drawn = true};
    return {.observation = make_observation(facts)};
}

struct RecordingWorker {
    Observation latest;
    std::array<Event, event_capacity> storage{};
    std::span<const Event> events;
    std::size_t frames{};
    std::size_t invalidations{};
    std::size_t stops{};

    void publish(const Observation& observation, std::span<const Event> batch) noexcept {
        ++frames;
        latest = observation;
        std::ranges::copy(batch, storage.begin());
        events = std::span{storage}.first(batch.size());
    }

    void invalidate([[maybe_unused]] MonoTime now) noexcept { ++invalidations; }

    void request_stop() noexcept { ++stops; }
};

template <typename Translator>
struct LoopFixture {
    RecordingWorker worker;
    GameLoop<Translator, RecordingWorker> loop{[](std::string_view) noexcept {},
        [] noexcept { return player; },
        [] noexcept { return true; }};

    void start() {
        loop.activate(worker, Settings{});
        loop.run_frame(gameplay);
    }
};
} // namespace fallout_gamebryo::test
