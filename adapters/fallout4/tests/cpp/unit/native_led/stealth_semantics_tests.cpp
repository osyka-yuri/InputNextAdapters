#include "native/runtime_profile.hpp"
#include "native/stealth_semantics.hpp"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace {

using namespace fallout4_adapter::native;

void check(bool condition, const char* message) {
    INFO(message);
    CHECK(condition);
}

namespace fixtures {

// Verbatim machine code prefixes from Fallout4.exe 1.10.163.0 (`0x243E0`) and 1.11.240.0
// (`0x666050`) Actor::IsSneaking.
inline constexpr std::array<std::uint8_t, actor_is_sneaking_inspect_bytes> og_is_sneaking{
    0x40,
    0x53,
    0x48,
    0x83,
    0xEC,
    0x20,
    0x8B,
    0x81,
    0x34,
    0x01,
    0x00,
    0x00,
    0x48,
    0x8B,
    0xD9,
    0x25,
    0x00,
    0x38,
    0x00,
    0x00,
    0x3D,
    0x00,
    0x08,
    0x00,
    0x00,
    0x75,
    0x35,
    0xBA,
    0x00,
    0x04,
    0x00,
    0x00,
    0x48,
    0x81,
    0xC1,
    0x28,
    0x01,
    0x00,
    0x00,
};

inline constexpr std::array<std::uint8_t, actor_is_sneaking_inspect_bytes> ae_is_sneaking{
    0x40,
    0x57,
    0x48,
    0x83,
    0xEC,
    0x20,
    0x8B,
    0x81,
    0x34,
    0x01,
    0x00,
    0x00,
    0x48,
    0x8B,
    0xF9,
    0x25,
    0x00,
    0x38,
    0x00,
    0x00,
    0x3D,
    0x00,
    0x08,
    0x00,
    0x00,
    0x75,
    0x72,
    0xBA,
    0x00,
    0x04,
    0x00,
    0x00,
    0x48,
    0x81,
    0xC1,
    0x28,
    0x01,
    0x00,
    0x00,
};

// Verbatim prefixes from Fallout4.exe 1.10.163.0 (`0xF0F190`) and 1.11.240.0 (`0xDB66B0`)
// ProcessLists::RequestHighestDetectionLevelAgainstActor.
inline constexpr std::array<std::uint8_t, detection_level_inspect_bytes> og_detection{
    0x4C,
    0x8B,
    0xDC,
    0x49,
    0x89,
    0x5B,
    0x10,
    0x55,
    0x56,
    0x57,
    0x41,
    0x54,
    0x41,
    0x55,
    0x41,
    0x56,
    0x41,
    0x57,
    0x48,
    0x83,
    0xEC,
    0x40,
    0x48,
    0x8B,
    0xD9,
    0x33,
    0xC9,
    0x4C,
    0x8B,
    0xE2,
    0x41,
    0x89,
    0x08,
    0x8B,
    0x05,
    0x4D,
    0xDC,
    0x9B,
    0x02,
    0x49,
    0x89,
    0x4B,
    0xB0,
    0x49,
    0x8D,
    0x53,
    0xB0,
    0x49,
    0x8D,
    0x4B,
    0x08,
    0xBE,
    0x18,
    0xFC,
    0xFF,
    0xFF,
    0x41,
    0x89,
    0x43,
    0x08,
    0x4D,
    0x8B,
    0xF8,
    0x44,
    0x8B,
    0xF6,
    0xE8,
    0x99,
    0x46,
    0x11,
    0xFF,
    0x8B,
    0x43,
    0x50,
    0x85,
    0xC0,
    0x75,
    0x04,
    0x33,
    0xFF,
};

inline constexpr std::array<std::uint8_t, detection_level_inspect_bytes> ae_detection{
    0x4C,
    0x8B,
    0xDC,
    0x49,
    0x89,
    0x53,
    0x10,
    0x53,
    0x55,
    0x56,
    0x57,
    0x41,
    0x54,
    0x41,
    0x55,
    0x41,
    0x56,
    0x41,
    0x57,
    0x48,
    0x83,
    0xEC,
    0x28,
    0x48,
    0x8B,
    0xD9,
    0x48,
    0x8B,
    0xFA,
    0x33,
    0xC9,
    0x49,
    0x8D,
    0x53,
    0x20,
    0x41,
    0x89,
    0x08,
    0xBE,
    0x18,
    0xFC,
    0xFF,
    0xFF,
    0x8B,
    0x05,
    0x9F,
    0xEB,
    0x32,
    0x02,
    0x4D,
    0x8B,
    0xE8,
    0x49,
    0x89,
    0x4B,
    0x20,
    0x44,
    0x8B,
    0xFE,
    0x49,
    0x8D,
    0x4B,
    0x08,
    0x89,
    0x44,
    0x24,
    0x70,
    0xE8,
    0x78,
    0x1E,
    0x7B,
    0xFF,
    0x8B,
    0x43,
    0x50,
    0x45,
    0x33,
    0xD2,
    0x85,
    0xC0,
};

inline constexpr std::array<std::uint8_t, 14U> abs_detour_14b{
    0xFF,
    0x25,
    0x00,
    0x00,
    0x00,
    0x00,
    0x78,
    0x56,
    0x34,
    0x12,
    0x01,
    0x00,
    0x00,
    0x00,
};

[[nodiscard]] std::vector<std::byte> make_shifted_window(std::span<const std::uint8_t> body) {
    std::vector<std::byte> memory(body.size() + 2U);
    memory.front() = std::byte{0xCC};
    std::ranges::transform(body, memory.begin() + 1, [](std::uint8_t byte) noexcept {
        return static_cast<std::byte>(byte);
    });
    memory.back() = std::byte{0x75};
    return memory;
}

} // namespace fixtures
} // namespace

TEST_CASE("fallout4.native_led.stealth_semantics.actor_is_sneaking_body_and_detours",
    "[unit][fallout4][native_led]") {
    check(valid_is_sneaking_body(std::as_bytes(std::span{fixtures::og_is_sneaking})) &&
              valid_is_sneaking_body(std::as_bytes(std::span{fixtures::ae_is_sneaking})),
        "verbatim OG and AE Actor::IsSneaking function bodies pass semantic verification");

    auto hooked_is_sneaking = fixtures::ae_is_sneaking;
    std::ranges::copy(fixtures::abs_detour_14b, hooked_is_sneaking.begin());
    check(valid_is_sneaking_body(std::as_bytes(std::span{hooked_is_sneaking})),
        "Actor::IsSneaking accepts external 14-byte detour hooks in its prologue");

    check(!valid_is_sneaking_body(std::as_bytes(std::span{fixtures::ae_is_sneaking})
                  .first(actor_is_sneaking_inspect_bytes - 1U)),
        "truncated Actor::IsSneaking slice is rejected");

    auto wrong_mask_sneaking = fixtures::og_is_sneaking;
    wrong_mask_sneaking[0x10U] = 0x39U;
    check(!valid_is_sneaking_body(std::as_bytes(std::span{wrong_mask_sneaking})),
        "arbitrary function lacking Actor::IsSneaking flag mask is rejected");

    for (const auto sneaking_body : {std::span<const std::uint8_t>{fixtures::og_is_sneaking},
             std::span<const std::uint8_t>{fixtures::ae_is_sneaking}}) {
        const auto memory = fixtures::make_shifted_window(sneaking_body);
        const std::span<const std::byte> span{memory};
        check(valid_is_sneaking_body(span.subspan(1U, actor_is_sneaking_inspect_bytes)) &&
                  !valid_is_sneaking_body(span.subspan(0U, actor_is_sneaking_inspect_bytes)) &&
                  !valid_is_sneaking_body(span.subspan(2U, actor_is_sneaking_inspect_bytes)),
            "Actor::IsSneaking rejects RVA - 1 and RVA + 1 entry shifts");
    }
}

TEST_CASE("fallout4.native_led.stealth_semantics.detection_level_body_and_shifts",
    "[unit][fallout4][native_led]") {
    check(valid_highest_detection_body(GameRuntime::og_1_10_163,
              std::as_bytes(std::span{fixtures::og_detection})) &&
              valid_highest_detection_body(GameRuntime::ae_1_11_240,
                  std::as_bytes(std::span{fixtures::ae_detection})),
        "verbatim OG and AE detection query function bodies pass semantic verification");
    check(!valid_highest_detection_body(GameRuntime::ae_1_11_240,
              std::as_bytes(std::span{fixtures::og_detection})) &&
              !valid_highest_detection_body(GameRuntime::og_1_10_163,
                  std::as_bytes(std::span{fixtures::ae_detection})),
        "cross-runtime detection query function bodies fail semantic verification");

    auto hooked_og_detection = fixtures::og_detection;
    auto hooked_ae_detection = fixtures::ae_detection;
    std::ranges::copy(fixtures::abs_detour_14b, hooked_og_detection.begin());
    std::ranges::copy(fixtures::abs_detour_14b, hooked_ae_detection.begin());
    check(valid_highest_detection_body(GameRuntime::og_1_10_163,
              std::as_bytes(std::span{hooked_og_detection})) &&
              valid_highest_detection_body(GameRuntime::ae_1_11_240,
                  std::as_bytes(std::span{hooked_ae_detection})),
        "RequestHighestDetectionLevelAgainstActor accepts prologue detour hooks");

    for (const auto& [runtime, body] : std::array{
             std::pair{GameRuntime::og_1_10_163,
                 std::span<const std::uint8_t>{fixtures::og_detection}},
             std::pair{GameRuntime::ae_1_11_240,
                 std::span<const std::uint8_t>{fixtures::ae_detection}},
         }) {
        const auto memory = fixtures::make_shifted_window(body);
        const std::span<const std::byte> span{memory};
        check(valid_highest_detection_body(runtime,
                  span.subspan(1U, detection_level_inspect_bytes)) &&
                  !valid_highest_detection_body(runtime,
                      span.subspan(0U, detection_level_inspect_bytes)) &&
                  !valid_highest_detection_body(runtime, span.subspan(0U)) &&
                  !valid_highest_detection_body(runtime,
                      span.subspan(2U, detection_level_inspect_bytes)),
            "RequestHighestDetectionLevelAgainstActor rejects RVA - 1 and RVA + 1 entry shifts");
    }

    check(!valid_highest_detection_body(GameRuntime::ae_1_11_240,
              std::as_bytes(std::span{fixtures::ae_detection})
                  .first(detection_level_inspect_bytes - 1U)),
        "truncated detection query slice is rejected");

    auto bogus_detection = fixtures::og_detection;
    bogus_detection[0x33U + 1U] = 0x19U; // Break -1000 baseline sentinel.
    check(!valid_highest_detection_body(GameRuntime::og_1_10_163,
              std::as_bytes(std::span{bogus_detection})),
        "wrong function lacking -1000 baseline sentinel and actor count read is rejected");
}
