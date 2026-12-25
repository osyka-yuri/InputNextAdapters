#pragma once

#include <fallout_gamebryo/model.hpp>

#include <cstdint>
#include <optional>

namespace fallout_gamebryo {
enum class DetectionState : std::uint8_t { hidden, caution, detected, danger };

[[nodiscard]] constexpr DetectionState
classify_detection(bool unseen, bool in_combat, std::int32_t detection_value) noexcept {
    if (unseen) {
        return DetectionState::caution;
    }
    if (in_combat) {
        return DetectionState::danger;
    }
    return detection_value > 0 ? DetectionState::detected : DetectionState::hidden;
}

class StealthDetection final {
public:
    using Reader = std::optional<DetectionState> (*)() noexcept;

    [[nodiscard]] bool bind(Reader read) noexcept;
    [[nodiscard]] std::optional<LedStealthSample> sample(const Observation& observation,
        bool sneaking) noexcept;

private:
    struct DetectionSample {
        MonoTime at;
        std::uint64_t epoch{};
        std::uint32_t player{};
        std::optional<LedStealthSample> value;
    };

    Reader read_{};
    std::optional<DetectionSample> last_read_;
};

} // namespace fallout_gamebryo
