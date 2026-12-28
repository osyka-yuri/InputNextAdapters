#pragma once

#include <array>
#include <cstddef>
#include <type_traits>

namespace fallout_new_vegas {
void install_input_hooks() noexcept;

namespace input {
// The native prompt refresh recursively compares every tile's name with strcmp.
// Check only on mode transitions, never while aiming or staying in one mode.
// Only internal child-list heads are pushed onto the stack; visit and stack caps bound both child
// and sibling cycles.
[[nodiscard]] bool can_refresh_prompts(const auto* root) noexcept {
    if (!root || !root->name.m_data) {
        return false;
    }
    const auto* const root_children = root->childList.GetFirstItem();
    if (!root_children) {
        return true;
    }
    using ChildNodePtr = std::remove_const_t<decltype(root_children)>;
    constexpr std::size_t max_pending_lists = 1024U;
    constexpr std::size_t max_visited_tiles = 16384U;
    std::array<ChildNodePtr, max_pending_lists> pending{};
    std::size_t count = 1U;
    std::size_t visited = 1U;
    pending[0] = root_children;
    while (count != 0U) {
        --count;
        for (const auto* node = pending[count]; node; node = node->next) {
            if (visited == max_visited_tiles) {
                return false;
            }
            ++visited;
            const auto* const child = node->child;
            if (!child || !child->name.m_data) {
                return false;
            }
            const auto* const grandchildren = child->childList.GetFirstItem();
            if (!grandchildren) {
                continue;
            }
            if (count >= pending.size()) {
                return false;
            }
            pending[count] = grandchildren;
            ++count;
        }
    }
    return true;
}
} // namespace input
} // namespace fallout_new_vegas
