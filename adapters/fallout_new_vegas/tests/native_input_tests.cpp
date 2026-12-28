#include "native_input.hpp"
#include "native_input_sites.hpp"

#include <catch2/catch_test_macros.hpp>
#include <fallout_gamebryo/call_site.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace fallout_new_vegas::tests {
namespace {
struct TestTile;

struct TestTileNode {
    TestTileNode* next{};
    TestTile* child{};
};

struct TestTile {
    struct Name {
        const char* m_data{"named"};
    } name;

    struct Children {
        TestTileNode* first{};

        [[nodiscard]] TestTileNode* GetFirstItem() const noexcept { return first; }
    } childList;
};
} // namespace

TEST_CASE("New Vegas input hooks target the frame poll and only the look device check",
    "[new-vegas][input][hooks]") {
    for (const auto& site : {input::poll, input::look}) {
        CHECK(fallout_gamebryo::matches_call_site(site, site.expected, site.target));
    }
    CHECK(input::poll.start + input::poll.call_offset == 0x0086F39EU);
    CHECK(input::look.start + input::look.call_offset == 0x009455A7U);
    // The conditional jump after the gamepad check must lead to the mouse branch.
    REQUIRE(input::look_bytes.at(15) == 0x0FU);
    REQUIRE(input::look_bytes.at(16) == 0x84U);
    std::uint32_t displacement{};
    std::memcpy(&displacement, input::look_bytes.data() + 17U, sizeof(displacement));
    CHECK(input::look.start + 21U + displacement == input::mouse_branch);
    for (const std::size_t offset : {0U, 19U}) {
        REQUIRE(input::mouse_axes_bytes.at(offset) == 0x6AU);
        CHECK(input::mouse_axes_bytes.at(offset + 1U) == (offset == 0U ? 1U : 2U));
        const fallout_gamebryo::CallSite axis{.start = input::mouse_branch,
            .call_offset = offset + 8U,
            .target = input::read_mouse,
            .expected = input::mouse_axes_bytes};
        CHECK(fallout_gamebryo::matches_call_site(axis, axis.expected, axis.target));
    }
}

TEST_CASE("New Vegas skips prompt refresh when a nested UI tile has no name",
    "[new-vegas][input]") {
    TestTile root;
    TestTile first;
    TestTile second;
    TestTile leaf;
    TestTileNode nested{.child = &leaf};
    second.childList.first = &nested;
    TestTileNode sibling{.child = &second};
    TestTileNode head{.next = &sibling, .child = &first};
    root.childList.first = &head;
    CHECK(input::can_refresh_prompts(&root));
    leaf.name.m_data = nullptr;
    CHECK_FALSE(input::can_refresh_prompts(&root));
    nested.child = nullptr;
    CHECK_FALSE(input::can_refresh_prompts(&root));
}

TEST_CASE("New Vegas prompt refresh checks root, skips queueing leaves and bounds cycles",
    "[new-vegas][input]") {
    SECTION("rejects null or unnamed root and accepts an empty root") {
        CHECK_FALSE(input::can_refresh_prompts(static_cast<const TestTile*>(nullptr)));

        TestTile root;
        CHECK(input::can_refresh_prompts(&root));
        root.name.m_data = nullptr;
        CHECK_FALSE(input::can_refresh_prompts(&root));
    }

    SECTION("checks all leaf siblings without consuming the pending stack") {
        constexpr std::size_t over_pending_limit = 1025U;
        TestTile root;
        std::vector<TestTile> leaves(over_pending_limit);
        std::vector<TestTileNode> leaf_nodes(over_pending_limit);
        for (std::size_t index = 0U; index < over_pending_limit; ++index) {
            leaf_nodes[index] = {.next = index + 1U < over_pending_limit ? &leaf_nodes[index + 1U]
                                                                         : nullptr,
                .child = &leaves[index]};
        }
        root.childList.first = leaf_nodes.data();
        CHECK(input::can_refresh_prompts(&root));
        leaves.back().name.m_data = nullptr;
        CHECK_FALSE(input::can_refresh_prompts(&root));
        leaves.back().name.m_data = "named";
        leaves.front().name.m_data = nullptr;
        CHECK_FALSE(input::can_refresh_prompts(&root));
    }

    SECTION("walks deep linear chains without consuming the pending stack") {
        constexpr std::size_t over_pending_limit = 1025U;
        std::vector<TestTile> chain(over_pending_limit + 1U);
        std::vector<TestTileNode> links(over_pending_limit);
        for (std::size_t index = 0U; index < over_pending_limit; ++index) {
            links[index] = {.child = &chain[index + 1U]};
            chain[index].childList.first = &links[index];
        }
        CHECK(input::can_refresh_prompts(&chain.front()));
        chain.back().name.m_data = nullptr;
        CHECK_FALSE(input::can_refresh_prompts(&chain.front()));
    }

    SECTION("enforces the pending stack limit for internal tiles") {
        constexpr std::size_t over_pending_limit = 1025U;
        TestTile root;
        TestTile shared_leaf;
        std::vector<TestTile> branches(over_pending_limit);
        std::vector<TestTileNode> leaf_links(over_pending_limit);
        std::vector<TestTileNode> branch_nodes(over_pending_limit);
        for (std::size_t index = 0U; index < over_pending_limit; ++index) {
            leaf_links[index] = {.child = &shared_leaf};
            branches[index].childList.first = &leaf_links[index];
            branch_nodes[index] = {
                .next = index + 1U < over_pending_limit ? &branch_nodes[index + 1U] : nullptr,
                .child = &branches[index]};
        }
        root.childList.first = &branch_nodes[1];
        CHECK(input::can_refresh_prompts(&root));
        root.childList.first = branch_nodes.data();
        CHECK_FALSE(input::can_refresh_prompts(&root));
    }

    SECTION("enforces the visited tile limit") {
        constexpr std::size_t over_visited_limit = 16384U;
        TestTile root;
        std::vector<TestTile> leaves(over_visited_limit);
        std::vector<TestTileNode> leaf_nodes(over_visited_limit);
        for (std::size_t index = 0U; index < over_visited_limit; ++index) {
            leaf_nodes[index] = {.next = index + 1U < over_visited_limit ? &leaf_nodes[index + 1U]
                                                                         : nullptr,
                .child = &leaves[index]};
        }
        root.childList.first = &leaf_nodes[1];
        CHECK(input::can_refresh_prompts(&root));
        root.childList.first = leaf_nodes.data();
        CHECK_FALSE(input::can_refresh_prompts(&root));
    }

    SECTION("terminates on child and sibling cycles") {
        TestTile cycle_first;
        TestTile cycle_second;
        TestTileNode to_second{.child = &cycle_second};
        TestTileNode to_first{.child = &cycle_first};
        cycle_first.childList.first = &to_second;
        cycle_second.childList.first = &to_first;
        CHECK_FALSE(input::can_refresh_prompts(&cycle_first));

        TestTile shared_leaf;
        TestTile sibling_cycle;
        TestTileNode self_link{.child = &shared_leaf};
        self_link.next = &self_link;
        sibling_cycle.childList.first = &self_link;
        CHECK_FALSE(input::can_refresh_prompts(&sibling_cycle));
    }
}
} // namespace fallout_new_vegas::tests
