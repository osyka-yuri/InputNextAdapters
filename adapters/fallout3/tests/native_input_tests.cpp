#include "native_hook_signatures.hpp"
#include "native_hook_sites.hpp"
#include "native_hooks.hpp"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstring>
#include <set>
#include <span>

namespace {
using fallout3_adapter::HookStatus;

TEST_CASE("Every Fallout 3 signature identifies a distinct call to its declared target",
    "[fallout3][hooks]") {
    using namespace fallout3_adapter::detail;
    std::set<std::uintptr_t> calls;
    const auto check_group = [&](std::span<const CallSite> sites) {
        for (const auto& site : sites) {
            CAPTURE(site.start, site.call_offset);
            REQUIRE(site.call_offset <= site.expected.size());
            REQUIRE(site.expected.size() - site.call_offset >= 5U);
            REQUIRE(site.expected[site.call_offset] == 0xE8U);
            const auto call = site.start + site.call_offset;
            CHECK(calls.insert(call).second);
            std::int32_t displacement{};
            std::memcpy(&displacement,
                site.expected.data() + site.call_offset + 1U,
                sizeof(displacement));
            CHECK(static_cast<std::int64_t>(call) + 5 + displacement == site.target);
        }
    };
    check_group(main_loop_sites);
    check_group(dry_fire_sites);
    check_group(hit_sites);
    check_group(explosion_hit_sites);
    check_group(attack_sites);
    check_group(lockpick_sites);
    check_group(terminal_sites);
    check_group(repair_sites);
    check_group(repair_self_sites);
    check_group(equip_sites);
    check_group(misc_stat_sites);
    check_group(update_input_sites);
    check_group(look_device_sites);
    CHECK(calls.size() == 32U);
}

TEST_CASE("The player look branch reads the native X and Y mouse axes", "[fallout3][hooks]") {
    using namespace fallout3_adapter::detail;
    const auto& site = look_device_sites.front();
    const auto branch = site.call_offset + 9U;
    REQUIRE(site.expected.size() >= branch + 6U);
    REQUIRE(site.expected[branch] == 0x0FU);
    REQUIRE(site.expected[branch + 1U] == 0x84U);
    std::int32_t displacement{};
    std::memcpy(&displacement, site.expected.data() + branch + 2U, sizeof(displacement));
    CHECK(static_cast<std::int64_t>(site.start + branch + 6U) + displacement == mouse_look_branch);
    CHECK(sig_mouse_look[1] == 1U);
    CHECK(sig_mouse_look[10] == 2U);
    for (const auto offset : {2U, 17U}) {
        REQUIRE(sig_mouse_look.at(offset) == 0xE8U);
        std::memcpy(&displacement, sig_mouse_look.data() + offset + 1U, sizeof(displacement));
        CHECK(static_cast<std::int64_t>(mouse_look_branch + offset + 5U) + displacement ==
              0x00BE8170U);
    }
}

TEST_CASE("Optional mouse aim reports a partial installation only when requested",
    "[fallout3][hooks]") {
    HookStatus status{.main_loop = true,
        .dry_fire = true,
        .attack = true,
        .hit = true,
        .misc_stat = true,
        .equip = true,
        .lockpick_break = true,
        .terminal_failure = true,
        .repair = true};
    CHECK(status.all_requested(false));
    CHECK_FALSE(status.all_requested(true));
    status.keyboard_mouse_bypass = true;
    CHECK_FALSE(status.all_requested(true));
    status.mouse_aim = true;
    CHECK(status.all_requested(true));
}

TEST_CASE("Native hook installation stops when the main loop hook fails", "[fallout3][hooks]") {
    std::size_t remaining_group_calls{};
    const auto status = fallout3_adapter::detail::install_hook_groups([] { return false; },
        [&remaining_group_calls](HookStatus&) { ++remaining_group_calls; });

    CHECK_FALSE(status.main_loop);
    CHECK_FALSE(status.complete());
    CHECK(remaining_group_calls == 0U);
}

TEST_CASE("Native hook installation proceeds after the main loop hook succeeds",
    "[fallout3][hooks]") {
    std::size_t remaining_group_calls{};
    const auto status = fallout3_adapter::detail::install_hook_groups([] { return true; },
        [&remaining_group_calls](HookStatus& partial) {
            ++remaining_group_calls;
            partial.dry_fire = true;
        });

    CHECK(status.main_loop);
    CHECK(status.dry_fire);
    CHECK(remaining_group_calls == 1U);
}
} // namespace
