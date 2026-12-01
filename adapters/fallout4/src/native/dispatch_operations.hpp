#pragma once

#include "native/diagnostic_logging.hpp"
#include "native/dispatch.hpp"
#include "native/ui_capture.hpp"
#include "native/ui_capture_abi.hpp"

#include <REL/ASM.h>

#include "common/native/module_memory.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace F4SE {
class TrampolineInterface;
}

namespace fallout4_adapter::native {

[[nodiscard]] inline bool
host_range_readable(std::uintptr_t image, std::uintptr_t address, std::size_t size) noexcept {
    using inputnext::adapters::native::accessible_module_range;
    using inputnext::adapters::native::MemoryAccess;
    // NOLINTNEXTLINE(performance-no-int-to-ptr) - Allocation base expected by VirtualQuery.
    return accessible_module_range(reinterpret_cast<const void*>(image),
        address,
        size,
        MemoryAccess::readable);
}

[[nodiscard]] inline bool
read_bytes(std::uintptr_t image, std::uintptr_t address, std::span<std::byte> output) noexcept {
    if (!host_range_readable(image, address, output.size())) {
        return false;
    }
    // NOLINTNEXTLINE(performance-no-int-to-ptr) - Numeric address space boundary for native hook code.
    std::memcpy(output.data(), reinterpret_cast<const void*>(address), output.size());
    return true;
}

[[nodiscard]] inline bool matches_bytes(std::uintptr_t image,
    std::uintptr_t address,
    std::span<const std::uint8_t> expected) noexcept {
    if (!host_range_readable(image, address, expected.size())) {
        return false;
    }
    // NOLINTNEXTLINE(performance-no-int-to-ptr) - Numeric address space boundary for signature check.
    return std::memcmp(reinterpret_cast<const void*>(address), expected.data(), expected.size()) ==
           0;
}

[[nodiscard]] inline std::optional<std::uintptr_t> read_manager_slot(std::uintptr_t image,
    std::uintptr_t manager_slot_rva) noexcept {
    std::uintptr_t pointer{};
    if (image > UINTPTR_MAX - manager_slot_rva ||
        !read_bytes(image,
            image + manager_slot_rva,
            std::as_writable_bytes(std::span{&pointer, 1U}))) {
        return std::nullopt;
    }
    return pointer;
}

[[nodiscard]] inline bool site_guards_match(std::uintptr_t image,
    const NativeDispatchProfile& profile) noexcept {
    if (image == 0 || image > UINTPTR_MAX - profile.main_message_loop_rva ||
        image > UINTPTR_MAX - profile.main_call_rva ||
        image > UINTPTR_MAX - profile.remap_button_rva ||
        image > UINTPTR_MAX - profile.helper_rva) {
        return false;
    }
    const auto main_call = image + profile.main_call_rva;
    if (main_call < profile.main_arguments.size()) {
        return false;
    }
    std::array<std::byte, native_dispatch_helper_guard.size()> helper{};
    std::array<std::byte, native_dispatch_remap_guard.size()> remap{};
    std::array<std::byte, 7U> arguments{};
    std::array<std::byte, 5U> call{};
    static_assert(sizeof(arguments) == sizeof(profile.main_arguments));
    static_assert(sizeof(call) == sizeof(profile.main_original_call));
    return read_bytes(image, image + profile.helper_rva, helper) &&
           read_bytes(image, image + profile.remap_button_rva, remap) &&
           read_bytes(image, main_call - arguments.size(), arguments) &&
           read_bytes(image, main_call, call) &&
           native_dispatch_original_guards_match(helper,
               remap,
               arguments,
               call,
               main_call,
               image,
               profile);
}

[[nodiscard]] inline bool main_arguments_match(std::uintptr_t site,
    std::uintptr_t image,
    std::span<const std::uint8_t> expected) noexcept {
    if (site < expected.size() || expected.size() > 7U) {
        return false;
    }
    std::array<std::byte, 7U> arguments{};
    const std::span<std::byte> actual{arguments.data(), expected.size()};
    return read_bytes(image, site - expected.size(), actual) &&
           std::memcmp(actual.data(), expected.data(), expected.size()) == 0;
}

template <std::size_t Size>
[[nodiscard]] inline bool entry_jump_matches(std::uintptr_t image,
    std::uintptr_t site,
    const std::array<std::uint8_t, Size>& original,
    std::uintptr_t cell) noexcept {
    constexpr auto jump_size = sizeof(REL::ASM::JMP6);
    static_assert(Size >= jump_size);
    std::array<std::byte, Size> actual{};
    if (!read_bytes(image, site, actual)) {
        return false;
    }
    return decode_ui_capture_jump6_target(actual, site) == cell &&
           std::memcmp(actual.data() + jump_size,
               original.data() + jump_size,
               actual.size() - jump_size) == 0;
}

[[nodiscard]] inline bool main_call_jump_matches(std::uintptr_t site,
    std::uintptr_t relay,
    std::uintptr_t image,
    std::span<const std::uint8_t> expected_arguments) noexcept {
    std::array<std::byte, 5> call{};
    return main_arguments_match(site, image, expected_arguments) && read_bytes(image, site, call) &&
           decode_native_dispatch_call5_target(call, site) == relay;
}

[[nodiscard]] inline bool main_call_original_matches(std::uintptr_t site,
    std::uintptr_t image,
    const NativeDispatchProfile& profile) noexcept {
    std::array<std::byte, 5> call{};
    return main_arguments_match(site, image, profile.main_arguments) &&
           read_bytes(image, site, call) &&
           std::memcmp(call.data(),
               profile.main_original_call.data(),
               profile.main_original_call.size()) == 0 &&
           image != 0 && image <= UINTPTR_MAX - profile.main_message_loop_rva &&
           decode_native_dispatch_call5_target(call, site) == image + profile.main_message_loop_rva;
}

template <class Platform>
class BasicNativeDispatchOperations final {
public:
    explicit BasicNativeDispatchOperations(Platform& platform) noexcept : platform_(platform) {}

    [[nodiscard]] bool preflight() noexcept {
        image = platform_.image_base();
        trampoline = platform_.trampoline();
        const auto* const profile = active_profile();
        if (image == 0 || !profile || !platform_.bindings_available()) {
            log_warn("Fallout 4 native dispatch preflight: executable image validation or verified "
                     "signatures did not match; compatibility not confirmed.");
            return false;
        }
        if (!platform_.interfaces_supported(trampoline)) {
            log_warn("Fallout 4 native dispatch preflight: F4SE messaging or trampoline interface "
                     "version mismatch.");
            return false;
        }
        const auto manager_slot = read_manager_slot(image, profile->manager_slot_rva);
        if (!manager_slot) {
            log_warn("Fallout 4 native dispatch preflight: manager slot at 0x{:X} is unreadable.",
                profile->manager_slot_rva);
            return false;
        }
        if (*manager_slot != 0) {
            log_warn("Fallout 4 native dispatch preflight: manager slot at 0x{:X} was not "
                     "empty (0x{:X}).",
                profile->manager_slot_rva,
                *manager_slot);
            return false;
        }
        if (!site_guards_match(image, *profile)) {
            log_warn("Fallout 4 native dispatch preflight: hook site byte guards are unreadable "
                     "or do not match original code.");
            return false;
        }
        return true;
    }

    [[nodiscard]] bool prepare() noexcept {
        const auto* const profile = active_profile();
        if (!profile) {
            return false;
        }
        allocation = platform_.allocate_branch_pool(trampoline, native_dispatch_pool_size);
        if (!allocation) {
            log_error("Fallout 4 native dispatch prepare: unable to allocate {} bytes from "
                      "F4SE branch pool "
                      "(increasing iBranchTrampolineSize in f4se.ini may resolve this).",
                native_dispatch_pool_size);
            return false;
        }
        const auto address = reinterpret_cast<std::uintptr_t>(allocation);
        if (!emit_native_dispatch_resources(std::span{allocation, native_dispatch_pool_size},
                address,
                NativeDispatchTargets{
                    .helper_interceptor = platform_.helper_interceptor(),
                    .helper_continuation = image + profile->helper_rva + sizeof(REL::ASM::JMP6),
                    .main_wrapper = platform_.main_wrapper(),
                    .remap_interceptor = platform_.remap_interceptor(),
                    .remap_continuation =
                        image + profile->remap_button_rva + sizeof(REL::ASM::JMP6),
                },
                layout)) {
            return false;
        }

        if (!emit_ui_capture_entry_jump(helper_patch,
                image + profile->helper_rva,
                layout.helper.pointer_cell) ||
            !emit_ui_capture_entry_jump(remap_patch,
                image + profile->remap_button_rva,
                layout.remap_cell) ||
            !emit_native_dispatch_call5(main_patch,
                image + profile->main_call_rva,
                layout.main_relay) ||
            !platform_.flush_instruction_cache(address, native_dispatch_pool_size)) {
            return false;
        }
        std::memcpy(prepared_resources.data(), allocation, prepared_resources.size());
        return true;
    }

    [[nodiscard]] bool pin_and_publish() noexcept {
        const auto* const profile = active_profile();
        if (!profile || !allocation || image == 0 ||
            image > UINTPTR_MAX - profile->main_message_loop_rva) {
            return false;
        }
        const auto alloc_address = reinterpret_cast<std::uintptr_t>(allocation);
        if (layout.helper.original_gateway < alloc_address ||
            layout.remap_gateway < alloc_address ||
            layout.helper.original_gateway - alloc_address >= native_dispatch_pool_size ||
            layout.remap_gateway - alloc_address >= native_dispatch_pool_size) {
            return false;
        }
        const auto helper_offset =
            static_cast<std::size_t>(layout.helper.original_gateway - alloc_address);
        const auto remap_offset = static_cast<std::size_t>(layout.remap_gateway - alloc_address);
        if (!platform_.pin_module()) {
            return false;
        }
        pinned = true;
        const auto helper = reinterpret_cast<SeededOriginal>(allocation + helper_offset);
        const auto remap = reinterpret_cast<RemapOriginal>(allocation + remap_offset);
        const auto main_loop_address = image + profile->main_message_loop_rva;
        // NOLINTNEXTLINE(performance-no-int-to-ptr) - Validated game main-loop target at RVA.
        const auto main_loop = reinterpret_cast<MainMessageLoopOriginal>(main_loop_address);
        return platform_.publish_originals(helper, remap, main_loop);
    }

    [[nodiscard]] bool precommit() const noexcept {
        const auto* const profile = active_profile();
        if (!pinned || !profile || image != platform_.image_base() ||
            !platform_.bindings_available() || !platform_.interfaces_supported(trampoline) ||
            read_manager_slot(image, profile->manager_slot_rva) != std::uintptr_t{0U} ||
            !site_guards_match(image, *profile)) {
            return false;
        }
        return platform_.precommit();
    }

    [[nodiscard]] NativeDispatchAttemptInspection attempt_once(NativeDispatchSite site,
        std::uint8_t expected_owned_mask) noexcept {
        const auto* const profile = active_profile();
        if (!profile) {
            return {};
        }
        std::uintptr_t address{};
        const std::byte* patch{};
        std::size_t patch_size{};
        switch (site) {
        case NativeDispatchSite::helper:
            address = image + profile->helper_rva;
            patch = helper_patch.data();
            patch_size = helper_patch.size();
            break;
        case NativeDispatchSite::remap_button:
            address = image + profile->remap_button_rva;
            patch = remap_patch.data();
            patch_size = remap_patch.size();
            break;
        case NativeDispatchSite::main_message_loop:
            address = image + profile->main_call_rva;
            patch = main_patch.data();
            patch_size = main_patch.size();
            break;
        }
        const bool write_succeeded =
            platform_.write_safe(address, std::span<const std::byte>{patch, patch_size});
        const bool instruction_cache_flushed =
            platform_.flush_instruction_cache(address, patch_size);
        const bool all_sites_safe = resources_match() && sites_are_original_or_owned();
        const bool expected_prefix = all_sites_safe && sites_match_mask(expected_owned_mask);
        return NativeDispatchAttemptInspection{
            .all_sites_safe = all_sites_safe,
            .expected_prefix = expected_prefix,
            .write_succeeded = write_succeeded,
            .instruction_cache_flushed = instruction_cache_flushed,
        };
    }

    void retain_disabled() const noexcept { platform_.retain_disabled(); }

    void fatal_control_flow() const noexcept { platform_.fatal_control_flow(); }

private:
    std::uintptr_t image{};
    const F4SE::TrampolineInterface* trampoline{};
    std::byte* allocation{};
    NativeDispatchLayout layout{};
    std::array<std::byte, native_dispatch_pool_size> prepared_resources{};
    std::array<std::byte, sizeof(REL::ASM::JMP6)> helper_patch{};
    std::array<std::byte, sizeof(REL::ASM::JMP6)> remap_patch{};
    std::array<std::byte, 5> main_patch{};
    bool pinned{};

    Platform& platform_;

    [[nodiscard]] const NativeDispatchProfile* active_profile() const noexcept {
        return platform_.profile();
    }

    [[nodiscard]] bool resources_match() const noexcept {
        return (allocation != nullptr) && layout.bytes_used <= prepared_resources.size() &&
               std::memcmp(allocation, prepared_resources.data(), prepared_resources.size()) == 0 &&
               reinterpret_cast<std::uintptr_t>(allocation) <=
                   UINTPTR_MAX - native_dispatch_pool_size &&
               layout.helper.pointer_cell ==
                   ((reinterpret_cast<std::uintptr_t>(allocation) + 7U) & ~std::uintptr_t{7U}) &&
               layout.main_relay == layout.helper.pointer_cell + 48U &&
               layout.remap_cell == layout.helper.pointer_cell + 64U &&
               layout.remap_gateway == layout.helper.pointer_cell + 72U;
    }

    [[nodiscard]] bool helper_is_original() const noexcept {
        const auto* const profile = active_profile();
        return profile &&
               matches_bytes(image, image + profile->helper_rva, native_dispatch_helper_guard);
    }

    [[nodiscard]] bool remap_is_original() const noexcept {
        const auto* const profile = active_profile();
        return profile &&
               matches_bytes(image, image + profile->remap_button_rva, native_dispatch_remap_guard);
    }

    [[nodiscard]] bool main_is_original() const noexcept {
        const auto* const profile = active_profile();
        return profile &&
               main_call_original_matches(image + profile->main_call_rva, image, *profile);
    }

    [[nodiscard]] bool helper_is_owned() const noexcept {
        const auto* const profile = active_profile();
        return profile && entry_jump_matches(image,
                              image + profile->helper_rva,
                              native_dispatch_helper_guard,
                              layout.helper.pointer_cell);
    }

    [[nodiscard]] bool remap_is_owned() const noexcept {
        const auto* const profile = active_profile();
        return profile && entry_jump_matches(image,
                              image + profile->remap_button_rva,
                              native_dispatch_remap_guard,
                              layout.remap_cell);
    }

    [[nodiscard]] bool main_is_owned() const noexcept {
        const auto* const profile = active_profile();
        return profile && main_call_jump_matches(image + profile->main_call_rva,
                              layout.main_relay,
                              image,
                              profile->main_arguments);
    }

    [[nodiscard]] bool sites_are_original_or_owned() const noexcept {
        return (helper_is_original() || helper_is_owned()) &&
               (remap_is_original() || remap_is_owned()) && (main_is_original() || main_is_owned());
    }

    [[nodiscard]] bool sites_match_mask(std::uint8_t mask) const noexcept {
        const bool helper_expected =
            (mask & (1U << std::to_underlying(NativeDispatchSite::helper))) != 0;
        const bool remap_expected =
            (mask & (1U << std::to_underlying(NativeDispatchSite::remap_button))) != 0;
        const bool main_expected =
            (mask & (1U << std::to_underlying(NativeDispatchSite::main_message_loop))) != 0;
        return (helper_expected ? helper_is_owned() : helper_is_original()) &&
               (remap_expected ? remap_is_owned() : remap_is_original()) &&
               (main_expected ? main_is_owned() : main_is_original());
    }
};

} // namespace fallout4_adapter::native
