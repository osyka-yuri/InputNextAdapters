#pragma once

#include <fallout_gamebryo/stealth_detection.hpp>

namespace fallout3_adapter {
[[nodiscard]] fallout_gamebryo::StealthDetection::Reader native_stealth_reader() noexcept;
} // namespace fallout3_adapter
