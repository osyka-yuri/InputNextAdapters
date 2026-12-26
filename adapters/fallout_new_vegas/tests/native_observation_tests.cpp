#include "../src/native_observation.hpp"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("New Vegas treats every phase of a per-round reload as reloading",
    "[new-vegas][observation]") {
    using fallout_new_vegas::is_reload_action;
    CHECK(is_reload_action(9));
    CHECK(is_reload_action(15));
    CHECK(is_reload_action(17));
    CHECK(is_reload_action(16));
    CHECK_FALSE(is_reload_action(-1));
    CHECK_FALSE(is_reload_action(8));
    CHECK_FALSE(is_reload_action(10));
    CHECK_FALSE(is_reload_action(14));
    CHECK_FALSE(is_reload_action(18));
}
