#include "common/native/byte_patch.hpp"
#include "common/native/byte_patch_transaction.hpp"
#include "common/tests/native/scripted_byte_patch_backend.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace {

using inputnext::adapters::native::apply_byte_patch_transaction;
using inputnext::adapters::native::BytePatchBackend;
using inputnext::adapters::native::BytePatchRequest;
using inputnext::adapters::native::BytePatchResult;
using inputnext::adapters::native::BytePatchTarget;
using inputnext::adapters::native::ByteWindowView;
using inputnext::adapters::native::ExecutableCodeRange;
using inputnext::adapters::native::PatchByteState;
using inputnext::adapters::native::PatchTransactionMode;
using inputnext::adapters::native::PatchTransactionStatus;
using inputnext::adapters::native::testing::ScriptedBytePatchBackend;

constexpr std::uint8_t original_opcode = 0x77U;
constexpr std::uint8_t patched_opcode = 0x75U;
constexpr std::size_t site_0_offset = 4U;
constexpr std::size_t site_1_offset = 16U;

using TwoSiteScriptedBackend = ScriptedBytePatchBackend<2U>;

struct BackendWithoutPreflight {
    [[nodiscard]] static std::optional<std::byte> read_byte(std::uintptr_t address) noexcept;
    [[nodiscard]] static BytePatchResult write_byte(BytePatchRequest request) noexcept;
};

struct ThrowingWriteBackend final : BackendWithoutPreflight {
    [[nodiscard]] static BytePatchResult write_byte(BytePatchRequest request);
    [[nodiscard]] static bool can_write_targets(std::span<const BytePatchTarget> targets) noexcept;
};

struct NonNoexceptPreflightBackend final : BackendWithoutPreflight {
    [[nodiscard]] bool can_write_targets(std::span<const BytePatchTarget> targets) const;
};

struct WrongReturnPreflightBackend final : BackendWithoutPreflight {
    [[nodiscard]] int can_write_targets(std::span<const BytePatchTarget> targets) const noexcept;
};

struct NonConstPreflightBackend final : BackendWithoutPreflight {
    [[nodiscard]] bool can_write_targets(std::span<const BytePatchTarget> targets) noexcept;
};

struct WrongParamPreflightBackend final : BackendWithoutPreflight {
    [[nodiscard]] bool can_write_targets(int target_count) const noexcept;
};

struct FixedExtentPreflightBackend final : BackendWithoutPreflight {
    [[nodiscard]] bool can_write_targets(
        std::span<const BytePatchTarget, 2> targets) const noexcept;
    [[nodiscard]] bool can_write_targets(
        std::span<const BytePatchTarget, 3> targets) const noexcept;
};

static_assert(BytePatchBackend<TwoSiteScriptedBackend>);
static_assert(!BytePatchBackend<BackendWithoutPreflight>);
static_assert(!BytePatchBackend<ThrowingWriteBackend>);
static_assert(!BytePatchBackend<NonNoexceptPreflightBackend>);
static_assert(!BytePatchBackend<WrongReturnPreflightBackend>);
static_assert(!BytePatchBackend<NonConstPreflightBackend>);
static_assert(!BytePatchBackend<WrongParamPreflightBackend>);
static_assert(!BytePatchBackend<FixedExtentPreflightBackend>);

constexpr std::array<std::uint8_t, 5> site_0_window{0x83U, 0xFFU, 0x01U, original_opcode, 0x08U};
constexpr std::array<std::uint8_t, 5> site_1_window{0x83U, 0xFEU, 0x01U, original_opcode, 0x16U};

std::vector<std::byte> make_patch_memory() {
    std::vector<std::byte> memory(32U, std::byte{0x90U});
    for (std::size_t index = 0U; index < site_0_window.size(); ++index) {
        memory[site_0_offset + index] = std::byte{site_0_window[index]};
        memory[site_1_offset + index] = std::byte{site_1_window[index]};
    }
    return memory;
}

std::array<BytePatchTarget, 2U> make_targets(std::uintptr_t base_address) noexcept {
    return {
        BytePatchTarget{
            .address = base_address + site_0_offset + 3U,
            .expected_original = std::byte{original_opcode},
            .patched_value = std::byte{patched_opcode},
        },
        BytePatchTarget{
            .address = base_address + site_1_offset + 3U,
            .expected_original = std::byte{original_opcode},
            .patched_value = std::byte{patched_opcode},
        },
    };
}

std::array<ByteWindowView, 2U> make_windows(std::uintptr_t base_address) noexcept {
    return {
        ByteWindowView{
            .base_address = base_address + site_0_offset,
            .expected_bytes = site_0_window,
            .patch_offset = 3U,
        },
        ByteWindowView{
            .base_address = base_address + site_1_offset,
            .expected_bytes = site_1_window,
            .patch_offset = 3U,
        },
    };
}

} // namespace

TEST_CASE("common.byte_patch.handles_write_failures", "[unit][common][byte_patch]") {
    auto memory = make_patch_memory();
    const auto base = reinterpret_cast<std::uintptr_t>(memory.data());
    const auto targets = make_targets(base);
    const auto windows = make_windows(base);
    const ExecutableCodeRange range{.base_address = base, .size = memory.size()};
    TwoSiteScriptedBackend backend{.memory = &memory, .base_address = base};

    SECTION("clean failure on site 0 leaves 0 changes") {
        backend.scripted_results[0] = BytePatchResult{
            .written = false,
            .cache_flushed = false,
            .protection_restored = true,
            .win32_error = 5U,
        };
        const auto report = apply_byte_patch_transaction(targets, windows, range, backend);
        CHECK(report.status == PatchTransactionStatus::write_failed_clean);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(report.all_caches_flushed);
        CHECK(report.all_protections_restored);
        CHECK(report.apply_win32_error == 5U);
        CHECK(report.rollback_win32_error == 0U);
        CHECK(backend.write_calls == 1U);
        CHECK(memory[site_0_offset + 3U] == std::byte{original_opcode});
    }

    SECTION("post-write cache flush failure on site 0 rolls back site 0") {
        backend.scripted_results[0] = BytePatchResult{
            .written = true,
            .cache_flushed = false,
            .protection_restored = true,
            .win32_error = 6U,
        };
        const auto report = apply_byte_patch_transaction(targets, windows, range, backend);
        CHECK(report.status == PatchTransactionStatus::write_failed_rolled_back);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(report.all_caches_flushed);
        CHECK(report.all_protections_restored);
        CHECK(report.apply_win32_error == 6U);
        CHECK(report.rollback_win32_error == 0U);
        REQUIRE(backend.write_calls == 2U);
        CHECK(backend.write_log[0].site_index == 0U);
        CHECK(backend.write_log[0].value == std::byte{patched_opcode});
        CHECK(backend.write_log[1].site_index == 0U);
        CHECK(backend.write_log[1].value == std::byte{original_opcode});
        CHECK(memory[site_0_offset + 3U] == std::byte{original_opcode});
        CHECK(memory[site_1_offset + 3U] == std::byte{original_opcode});
    }

    SECTION("post-write protection failure on site 0 rolls back byte and restores protection") {
        backend.scripted_results[0] = BytePatchResult{
            .written = true,
            .cache_flushed = true,
            .protection_restored = false,
            .win32_error = 87U,
        };
        const auto report = apply_byte_patch_transaction(targets, windows, range, backend);
        CHECK(report.status == PatchTransactionStatus::write_failed_rolled_back);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(report.all_caches_flushed);
        CHECK(report.all_protections_restored);
        CHECK(report.apply_win32_error == 87U);
        CHECK(report.rollback_win32_error == 0U);
        REQUIRE(backend.write_calls == 2U);
        CHECK(backend.write_log[0].site_index == 0U);
        CHECK(backend.write_log[1].site_index == 0U);
        CHECK(backend.write_log[1].value == std::byte{original_opcode});
        CHECK(backend.active_protection[0] == 0x20U);
        CHECK(memory[site_0_offset + 3U] == std::byte{original_opcode});
    }

    SECTION("post-write failure on site 1 rolls back both site 1 and site 0") {
        backend.scripted_results[0] = BytePatchResult{
            .written = true,
            .cache_flushed = true,
            .protection_restored = true,
        };
        backend.scripted_results[1] = BytePatchResult{
            .written = true,
            .cache_flushed = false,
            .protection_restored = true,
        };
        const auto report = apply_byte_patch_transaction(targets, windows, range, backend);
        CHECK(report.status == PatchTransactionStatus::write_failed_rolled_back);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(report.all_caches_flushed);
        CHECK(report.all_protections_restored);
        REQUIRE(backend.write_calls == 4U);
        CHECK(backend.write_log[0].site_index == 0U);
        CHECK(backend.write_log[0].address == targets[0].address);
        CHECK(backend.write_log[0].value == std::byte{patched_opcode});
        CHECK(backend.write_log[1].site_index == 1U);
        CHECK(backend.write_log[1].address == targets[1].address);
        CHECK(backend.write_log[1].value == std::byte{patched_opcode});
        CHECK(backend.write_log[2].site_index == 1U);
        CHECK(backend.write_log[2].address == targets[1].address);
        CHECK(backend.write_log[2].value == std::byte{original_opcode});
        CHECK(backend.write_log[3].site_index == 0U);
        CHECK(backend.write_log[3].address == targets[0].address);
        CHECK(backend.write_log[3].value == std::byte{original_opcode});
        CHECK(memory[site_0_offset + 3U] == std::byte{original_opcode});
        CHECK(memory[site_1_offset + 3U] == std::byte{original_opcode});
    }
}

TEST_CASE("common.byte_patch.reports_incomplete_rollback", "[unit][common][byte_patch]") {
    auto memory = make_patch_memory();
    const auto base = reinterpret_cast<std::uintptr_t>(memory.data());
    const auto targets = make_targets(base);
    const auto windows = make_windows(base);
    const ExecutableCodeRange range{.base_address = base, .size = memory.size()};
    TwoSiteScriptedBackend backend{.memory = &memory, .base_address = base};

    SECTION("cache flush fails during rollback -> reports original bytes with cache degraded") {
        backend.scripted_results[0] = BytePatchResult{
            .written = true,
            .cache_flushed = true,
            .protection_restored = true,
        };
        backend.scripted_results[1] = BytePatchResult{
            .written = true,
            .cache_flushed = false,
            .protection_restored = true,
            .win32_error = 6U,
        };
        backend.scripted_results[2] = BytePatchResult{
            .written = true,
            .cache_flushed = true,
            .protection_restored = true,
        };
        backend.scripted_results[3] = BytePatchResult{
            .written = true,
            .cache_flushed = false,
            .protection_restored = true,
            .win32_error = 1450U,
        };
        const auto report = apply_byte_patch_transaction(targets, windows, range, backend);
        CHECK(report.status == PatchTransactionStatus::write_failed_partial);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK_FALSE(report.all_caches_flushed);
        CHECK(report.all_protections_restored);
        CHECK(report.apply_win32_error == 6U);
        CHECK(report.rollback_win32_error == 1450U);
        CHECK(memory[site_0_offset + 3U] == std::byte{original_opcode});
        CHECK(memory[site_1_offset + 3U] == std::byte{original_opcode});
    }

    SECTION("protection restore fails during rollback -> reports degraded protection") {
        backend.scripted_results[0] = BytePatchResult{
            .written = true,
            .cache_flushed = true,
            .protection_restored = false,
        };
        backend.scripted_results[1] = BytePatchResult{
            .written = true,
            .cache_flushed = true,
            .protection_restored = false,
            .win32_error = 5U,
        };
        const auto report = apply_byte_patch_transaction(targets, windows, range, backend);
        CHECK(report.status == PatchTransactionStatus::write_failed_partial);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(report.all_caches_flushed);
        CHECK_FALSE(report.all_protections_restored);
        CHECK(report.apply_win32_error == 0U);
        CHECK(report.rollback_win32_error == 5U);
        CHECK(backend.active_protection[0] == 0x40U);
    }

    SECTION("rollback byte write fails -> reports partial with mixed byte state") {
        backend.scripted_results[0] = BytePatchResult{
            .written = true,
            .cache_flushed = true,
            .protection_restored = true,
        };
        backend.scripted_results[1] = BytePatchResult{
            .written = false,
            .cache_flushed = false,
            .protection_restored = true,
        };
        backend.scripted_results[2] = BytePatchResult{
            .written = false,
            .cache_flushed = false,
            .protection_restored = true,
        };
        const auto report = apply_byte_patch_transaction(targets, windows, range, backend);
        CHECK(report.status == PatchTransactionStatus::write_failed_partial);
        CHECK(report.byte_state == PatchByteState::mixed);
        CHECK(memory[site_0_offset + 3U] == std::byte{patched_opcode});
        CHECK(memory[site_1_offset + 3U] == std::byte{original_opcode});
    }
}

TEST_CASE("common.byte_patch.revalidates_targets_and_windows", "[unit][common][byte_patch]") {
    auto memory = make_patch_memory();
    const auto base = reinterpret_cast<std::uintptr_t>(memory.data());
    const auto targets = make_targets(base);
    const auto windows = make_windows(base);
    const ExecutableCodeRange range{.base_address = base, .size = memory.size()};
    TwoSiteScriptedBackend backend{.memory = &memory, .base_address = base};

    SECTION("external change to patch byte aborts before writes") {
        memory[site_0_offset + 3U] = std::byte{0x90U};
        const auto report = apply_byte_patch_transaction(targets, windows, range, backend);
        CHECK(report.status == PatchTransactionStatus::verification_failed);
        CHECK(report.byte_state == PatchByteState::unknown);
        CHECK(backend.write_calls == 0U);
    }

    SECTION("external change to surrounding window byte aborts before writes") {
        memory[site_1_offset + 4U] = std::byte{0x22U};
        const auto report = apply_byte_patch_transaction(targets, windows, range, backend);
        CHECK(report.status == PatchTransactionStatus::verification_failed);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(backend.write_calls == 0U);
    }

    SECTION("verify_already_patched rejects original bytes before writes") {
        const auto report = apply_byte_patch_transaction(targets,
            windows,
            range,
            backend,
            PatchTransactionMode::verify_already_patched);
        CHECK(report.status == PatchTransactionStatus::verification_failed);
        CHECK(report.byte_state == PatchByteState::original);
        CHECK(backend.write_calls == 0U);
    }

    SECTION("repeated apply verifies context and detects already patched targets") {
        const auto applied = apply_byte_patch_transaction(targets, windows, range, backend);
        REQUIRE(applied.status == PatchTransactionStatus::applied);
        CHECK(applied.byte_state == PatchByteState::patched);
        CHECK(backend.write_calls == 2U);

        const auto repeated = apply_byte_patch_transaction(targets, windows, range, backend);
        CHECK(repeated.status == PatchTransactionStatus::already_patched);
        CHECK(repeated.byte_state == PatchByteState::patched);
        CHECK(backend.write_calls == 2U);
    }
}

TEST_CASE("common.byte_patch.rejects_invalid_targets_and_windows", "[unit][common][byte_patch]") {
    auto memory = make_patch_memory();
    const auto base = reinterpret_cast<std::uintptr_t>(memory.data());
    const auto targets = make_targets(base);
    const auto windows = make_windows(base);
    const ExecutableCodeRange range{.base_address = base, .size = memory.size()};
    TwoSiteScriptedBackend backend{.memory = &memory, .base_address = base};

    SECTION("rejects absent and opcode-only signature windows before reading") {
        CHECK(apply_byte_patch_transaction(targets, {}, range, backend).status ==
              PatchTransactionStatus::rejected_plan);

        auto opcode_only_windows = windows;
        opcode_only_windows[0] = ByteWindowView{
            .base_address = targets[0].address,
            .expected_bytes = std::span{&original_opcode, 1U},
            .patch_offset = 0U,
        };
        CHECK(apply_byte_patch_transaction(targets, opcode_only_windows, range, backend).status ==
              PatchTransactionStatus::rejected_plan);
        CHECK(backend.read_calls == 0U);
        CHECK(backend.write_calls == 0U);
    }

    SECTION("rejects mismatched window count") {
        const auto short_windows = std::span<const ByteWindowView>{windows}.first(1U);
        const auto report = apply_byte_patch_transaction(targets, short_windows, range, backend);
        CHECK(report.status == PatchTransactionStatus::rejected_plan);
        CHECK(report.byte_state == PatchByteState::unknown);
        CHECK(backend.read_calls == 0U);
        CHECK(backend.write_calls == 0U);
    }

    SECTION("rejects window whose patch address does not match target address") {
        auto shifted_windows = windows;
        shifted_windows[1].patch_offset = 2U;
        const auto report = apply_byte_patch_transaction(targets, shifted_windows, range, backend);
        CHECK(report.status == PatchTransactionStatus::rejected_plan);
        CHECK(backend.read_calls == 0U);
    }

    SECTION("rejects duplicate target addresses and noop target") {
        auto duplicate_targets = targets;
        duplicate_targets[1].address = duplicate_targets[0].address;
        const std::array duplicate_windows{windows[0], windows[0]};
        CHECK(apply_byte_patch_transaction(duplicate_targets, duplicate_windows, range, backend)
                  .status == PatchTransactionStatus::rejected_plan);

        auto noop_targets = targets;
        noop_targets[0].patched_value = noop_targets[0].expected_original;
        CHECK(apply_byte_patch_transaction(noop_targets, windows, range, backend).status ==
              PatchTransactionStatus::rejected_plan);
        CHECK(backend.read_calls == 0U);
    }

    SECTION("rejects window or range extending beyond upper bounds") {
        const ExecutableCodeRange truncated_range{.base_address = base, .size = 20U};
        CHECK(apply_byte_patch_transaction(targets, windows, truncated_range, backend).status ==
              PatchTransactionStatus::rejected_plan);

        const ExecutableCodeRange overflow_range{
            .base_address = std::numeric_limits<std::uintptr_t>::max() - 8U,
            .size = 32U,
        };
        CHECK(apply_byte_patch_transaction(targets, windows, overflow_range, backend).status ==
              PatchTransactionStatus::rejected_plan);
        CHECK(backend.read_calls == 0U);
    }

    SECTION("rejects foreign target byte inside another signature window") {
        // Mutual collision: Window 0 spans [4..9) (target 7), Window 1 spans [6..11) (target 8).
        std::vector<std::byte> tight_memory(20U, std::byte{0x90U});
        tight_memory[7] = std::byte{original_opcode};
        tight_memory[8] = std::byte{original_opcode};
        constexpr std::array<std::uint8_t, 5> first_window{0x90U,
            0x90U,
            0x90U,
            original_opcode,
            original_opcode};
        constexpr std::array<std::uint8_t, 5> second_window{0x90U,
            original_opcode,
            original_opcode,
            0x90U,
            0x90U};
        const auto tight_base = reinterpret_cast<std::uintptr_t>(tight_memory.data());
        const ExecutableCodeRange tight_range{.base_address = tight_base,
            .size = tight_memory.size()};
        TwoSiteScriptedBackend tight_backend{.memory = &tight_memory, .base_address = tight_base};
        const std::array<BytePatchTarget, 2U> colliding_targets{
            BytePatchTarget{
                .address = tight_base + 7U,
                .expected_original = std::byte{original_opcode},
                .patched_value = std::byte{patched_opcode},
            },
            BytePatchTarget{
                .address = tight_base + 8U,
                .expected_original = std::byte{original_opcode},
                .patched_value = std::byte{patched_opcode},
            },
        };
        const std::array<ByteWindowView, 2U> colliding_windows{
            ByteWindowView{
                .base_address = tight_base + 4U,
                .expected_bytes = first_window,
                .patch_offset = 3U,
            },
            ByteWindowView{
                .base_address = tight_base + 6U,
                .expected_bytes = second_window,
                .patch_offset = 2U,
            },
        };
        const auto report = apply_byte_patch_transaction(colliding_targets,
            colliding_windows,
            tight_range,
            tight_backend);
        CHECK(report.status == PatchTransactionStatus::rejected_plan);
        CHECK(report.byte_state == PatchByteState::unknown);

        // One-way collision: Target 1 (10) is outside Window 0 [4..9), but Target 0 (7) enters
        // Window 1 [7..12).
        std::vector<std::byte> one_way_memory(20U, std::byte{0x90U});
        one_way_memory[7] = std::byte{original_opcode};
        one_way_memory[10] = std::byte{original_opcode};
        constexpr std::array<std::uint8_t, 5> clean_window_0{0x90U,
            0x90U,
            0x90U,
            original_opcode,
            0x90U};
        constexpr std::array<std::uint8_t, 5> encroaching_window_1{original_opcode,
            0x90U,
            0x90U,
            original_opcode,
            0x90U};
        const auto one_way_base = reinterpret_cast<std::uintptr_t>(one_way_memory.data());
        const ExecutableCodeRange one_way_range{.base_address = one_way_base,
            .size = one_way_memory.size()};
        TwoSiteScriptedBackend one_way_backend{.memory = &one_way_memory,
            .base_address = one_way_base};
        const std::array<BytePatchTarget, 2U> one_way_targets{
            BytePatchTarget{
                .address = one_way_base + 7U,
                .expected_original = std::byte{original_opcode},
                .patched_value = std::byte{patched_opcode},
            },
            BytePatchTarget{
                .address = one_way_base + 10U,
                .expected_original = std::byte{original_opcode},
                .patched_value = std::byte{patched_opcode},
            },
        };
        const std::array<ByteWindowView, 2U> one_way_windows{
            ByteWindowView{
                .base_address = one_way_base + 4U,
                .expected_bytes = clean_window_0,
                .patch_offset = 3U,
            },
            ByteWindowView{
                .base_address = one_way_base + 7U,
                .expected_bytes = encroaching_window_1,
                .patch_offset = 3U,
            },
        };
        const auto one_way_report = apply_byte_patch_transaction(one_way_targets,
            one_way_windows,
            one_way_range,
            one_way_backend);
        CHECK(one_way_report.status == PatchTransactionStatus::rejected_plan);
        CHECK(one_way_report.byte_state == PatchByteState::unknown);
        CHECK(tight_backend.read_calls == 0U);
        CHECK(tight_backend.write_calls == 0U);
        CHECK(one_way_backend.read_calls == 0U);
        CHECK(one_way_backend.write_calls == 0U);
    }

    SECTION("allows safely overlapping surrounding windows and preserves idempotency") {
        std::vector<std::byte> overlap_memory(20U, std::byte{0x90U});
        overlap_memory[5] = std::byte{original_opcode};
        overlap_memory[10] = std::byte{original_opcode};
        constexpr std::array<std::uint8_t, 5> left_window{0x90U,
            original_opcode,
            0x90U,
            0x90U,
            0x90U};
        constexpr std::array<std::uint8_t, 5> right_window{0x90U,
            0x90U,
            0x90U,
            original_opcode,
            0x90U};
        const auto overlap_base = reinterpret_cast<std::uintptr_t>(overlap_memory.data());
        const ExecutableCodeRange overlap_range{.base_address = overlap_base,
            .size = overlap_memory.size()};
        TwoSiteScriptedBackend overlap_backend{.memory = &overlap_memory,
            .base_address = overlap_base};
        const std::array<BytePatchTarget, 2U> overlap_targets{
            BytePatchTarget{
                .address = overlap_base + 5U,
                .expected_original = std::byte{original_opcode},
                .patched_value = std::byte{patched_opcode},
            },
            BytePatchTarget{
                .address = overlap_base + 10U,
                .expected_original = std::byte{original_opcode},
                .patched_value = std::byte{patched_opcode},
            },
        };
        // Left spans [4..9), Right spans [7..12): [7..9) overlaps cleanly on untouched bytes.
        const std::array<ByteWindowView, 2U> safe_windows{
            ByteWindowView{
                .base_address = overlap_base + 4U,
                .expected_bytes = left_window,
                .patch_offset = 1U,
            },
            ByteWindowView{
                .base_address = overlap_base + 7U,
                .expected_bytes = right_window,
                .patch_offset = 3U,
            },
        };
        const auto first_apply = apply_byte_patch_transaction(overlap_targets,
            safe_windows,
            overlap_range,
            overlap_backend);
        REQUIRE(first_apply.status == PatchTransactionStatus::applied);
        CHECK(overlap_backend.write_calls == 2U);

        const auto second_apply = apply_byte_patch_transaction(overlap_targets,
            safe_windows,
            overlap_range,
            overlap_backend);
        CHECK(second_apply.status == PatchTransactionStatus::already_patched);
        CHECK(second_apply.byte_state == PatchByteState::patched);
        CHECK(overlap_backend.write_calls == 2U);
    }

    SECTION("rejects expected_bytes mismatch at patch_offset") {
        constexpr std::array<std::uint8_t, 5> wrong_patch_window{0x83U,
            0xFEU,
            0x01U,
            patched_opcode,
            0x16U};
        auto bad_windows = windows;
        bad_windows[1].expected_bytes = wrong_patch_window;

        CHECK(apply_byte_patch_transaction(targets, bad_windows, range, backend).status ==
              PatchTransactionStatus::rejected_plan);
        CHECK(apply_byte_patch_transaction(targets,
                  bad_windows,
                  range,
                  backend,
                  PatchTransactionMode::verify_already_patched)
                  .status == PatchTransactionStatus::rejected_plan);
        CHECK(backend.read_calls == 0U);
        CHECK(backend.write_calls == 0U);
    }

    SECTION("checks write capability only after verifying live bytes") {
        TwoSiteScriptedBackend preflight_backend{
            .memory = &memory,
            .base_address = base,
            .allow_writes = false,
        };
        const auto rejected_report =
            apply_byte_patch_transaction(targets, windows, range, preflight_backend);
        CHECK(rejected_report.status == PatchTransactionStatus::rejected_plan);
        CHECK(rejected_report.byte_state == PatchByteState::original);
        CHECK(preflight_backend.read_calls > 0U);
        CHECK(preflight_backend.write_calls == 0U);

        preflight_backend.allow_writes = true;
        const auto applied_report =
            apply_byte_patch_transaction(targets, windows, range, preflight_backend);
        CHECK(applied_report.status == PatchTransactionStatus::applied);
        CHECK(applied_report.byte_state == PatchByteState::patched);
    }

    SECTION("verifies already patched bytes and surroundings even when writes are unsupported") {
        for (const auto& target : targets) {
            memory[target.address - base] = target.patched_value;
        }
        backend.allow_writes = false;

        const auto verified_report = apply_byte_patch_transaction(targets,
            windows,
            range,
            backend,
            PatchTransactionMode::verify_already_patched);
        CHECK(verified_report.status == PatchTransactionStatus::already_patched);
        CHECK(verified_report.byte_state == PatchByteState::patched);

        memory[site_1_offset + 4U] = std::byte{0x22U};
        const auto changed_report = apply_byte_patch_transaction(targets,
            windows,
            range,
            backend,
            PatchTransactionMode::verify_already_patched);
        CHECK(changed_report.status == PatchTransactionStatus::verification_failed);
        CHECK(changed_report.byte_state == PatchByteState::patched);
        CHECK(backend.write_calls == 0U);
    }
}
