#include <catch2/catch_test_macros.hpp>

#include <fallout_gamebryo/call_site.hpp>
#include <fallout_gamebryo/native_hook_patching.hpp>

#include <Windows.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace fallout_gamebryo::tests {
namespace {
constexpr std::array<std::uint8_t, 7U>
    original_bytes{0x55U, 0xE8U, 0x05U, 0x00U, 0x00U, 0x00U, 0xC3U};
constexpr CallSite test_site{.start = 0x1000U,
    .call_offset = 1U,
    .target = 0x100BU,
    .expected = original_bytes};
} // namespace

TEST_CASE("fallout_gamebryo.native_hook.validates_call_layout", "[fallout-gamebryo][hooks]") {
    CHECK(valid_call_site(test_site));
    CHECK_FALSE(valid_call_site(CallSite{.start = 0x1000U,
        .call_offset = original_bytes.size(),
        .target = 0x100BU,
        .expected = original_bytes}));

    auto non_call = original_bytes;
    non_call[1] = 0x90U;
    CHECK_FALSE(valid_call_site(
        CallSite{.start = 0x1000U, .call_offset = 1U, .target = 0x100BU, .expected = non_call}));
}

TEST_CASE("fallout_gamebryo.native_hook.matches_call_target_and_surrounding_bytes",
    "[fallout-gamebryo][hooks]") {
    auto hooked_bytes = original_bytes;
    constexpr std::int32_t hook_offset = 0x200 - 0x1006;
    std::memcpy(hooked_bytes.data() + 2U, &hook_offset, sizeof(hook_offset));

    CHECK(matches_call_site(test_site, hooked_bytes, 0x200U));
    CHECK_FALSE(matches_call_site(test_site, hooked_bytes, test_site.target));
    hooked_bytes.back() = 0x90U;
    CHECK_FALSE(matches_call_site(test_site, hooked_bytes, 0x200U));
}

TEST_CASE("fallout_gamebryo.native_hook.calculates_modular_x86_rel32_offsets",
    "[fallout-gamebryo][hooks]") {
    CHECK(relative_call_offset(0x2000U, 0x2100U) == 0x100);
    CHECK(relative_call_offset(0x2100U, 0x2000U) == -0x100);
    CHECK(relative_call_offset(0U, 0x7FFFFFFFU) == std::numeric_limits<std::int32_t>::max());
    CHECK(relative_call_offset(0U, 0x80000000U) == std::numeric_limits<std::int32_t>::min());
    CHECK(relative_call_offset(0U, 0x80000001U) == -std::numeric_limits<std::int32_t>::max());
    CHECK(relative_call_offset(0xFFFFFFFEU, 1U) == 3);
}

#if defined(_MSC_VER) && defined(_M_IX86)
namespace {
// Isolate the never-executed bytes in the test image. The real installer requires
// an executable image region, and must restore both its contents and protection.
#    pragma section(".inxtest", read, execute)
__declspec(allocate(".inxtest")) std::array<std::uint8_t, 7> fixture = original_bytes;
std::array<std::uint8_t, 4> writable_data{};

// The installer writes through a native address. Read the actual bytes again
// rather than letting the optimizer reuse the static initializer.
[[nodiscard]] auto observed_bytes() noexcept {
    const volatile auto* data = fixture.data();
    auto bytes = original_bytes;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = data[i];
    }
    return bytes;
}
} // namespace

TEST_CASE("Gamebryo rolls back a camera call if the next site changes after verification",
    "[fallout-gamebryo][hooks]") {
    const auto* const module = GetModuleHandleW(nullptr);
    const auto address = std::bit_cast<std::uintptr_t>(fixture.data());
    const CallSite site{.start = address,
        .call_offset = 1U,
        .target = address + 11U,
        .expected = original_bytes};
    MEMORY_BASIC_INFORMATION before{};
    REQUIRE(VirtualQuery(fixture.data(), &before, sizeof(before)) == sizeof(before));
    REQUIRE(verify_site(module, site));
    const CallPatch first{.site = site, .replacement = address + 20U};
    const CallPatch zero_replacement{.site = site};
    CHECK(patch_call_operand(zero_replacement, CallPatchDirection::apply) ==
          HookInstallStatus::incompatible_site);
    CHECK(patch_call_operand(zero_replacement, CallPatchDirection::restore) ==
          HookInstallStatus::incompatible_site);
    const CallPatch zero_start{.site = CallSite{.start = 0U,
                                   .call_offset = 1U,
                                   .target = address + 11U,
                                   .expected = original_bytes},
        .replacement = address + 20U};
    CHECK(patch_call_operand(zero_start, CallPatchDirection::apply) ==
          HookInstallStatus::incompatible_site);
    const CallPatch zero_target{
        .site =
            CallSite{.start = address, .call_offset = 1U, .target = 0U, .expected = original_bytes},
        .replacement = address + 20U};
    CHECK(patch_call_operand(zero_target, CallPatchDirection::apply) ==
          HookInstallStatus::incompatible_site);
    const CallPatch overflow_start{
        .site = CallSite{.start = std::numeric_limits<std::uintptr_t>::max() - 1U,
            .call_offset = 1U,
            .target = address + 11U,
            .expected = original_bytes},
        .replacement = address + 20U};
    CHECK(patch_call_operand(overflow_start, CallPatchDirection::apply) ==
          HookInstallStatus::incompatible_site);
    const std::array invalid_group{first, zero_replacement};
    CHECK(install_group(module, invalid_group) == HookInstallStatus::incompatible_site);
    CHECK(observed_bytes() == original_bytes);
    CHECK(patch_call_operand(first, CallPatchDirection::restore) ==
          HookInstallStatus::signature_changed);
    CHECK(observed_bytes() == original_bytes);
    // Both checks pass up front. The second then encounters the first replacement.
    const std::array conflict{first, CallPatch{.site = site, .replacement = address + 40U}};
    CHECK(install_group(module, conflict) == HookInstallStatus::signature_changed);
    CHECK(observed_bytes() == original_bytes);
    CHECK(verify_site(module, site));

    const std::array single{first};
    REQUIRE(install_group(module, single) == HookInstallStatus::installed);
    CHECK(matches_call_site(site, observed_bytes(), first.replacement));
    CHECK(install_group(module, single) == HookInstallStatus::incompatible_site);
    CHECK(matches_call_site(site, observed_bytes(), first.replacement));
    CHECK(patch_call_operand(first, CallPatchDirection::restore) == HookInstallStatus::installed);
    CHECK(observed_bytes() == original_bytes);
    MEMORY_BASIC_INFORMATION after{};
    REQUIRE(VirtualQuery(fixture.data(), &after, sizeof(after)) == sizeof(after));
    CHECK(after.Protect == before.Protect);
}

TEST_CASE("Gamebryo validates executable code range boundaries", "[fallout-gamebryo][hooks]") {
    const void* const module = GetModuleHandleW(nullptr);
    const auto address = std::bit_cast<std::uintptr_t>(fixture.data());
    MEMORY_BASIC_INFORMATION region{};
    REQUIRE(VirtualQuery(fixture.data(), &region, sizeof(region)) == sizeof(region));
    const auto region_base = std::bit_cast<std::uintptr_t>(region.BaseAddress);

    CHECK(is_executable_code_region(module,
        {.base_address = address, .size = original_bytes.size()}));
    CHECK_FALSE(is_executable_code_region(nullptr,
        {.base_address = address, .size = original_bytes.size()}));
    CHECK_FALSE(
        is_executable_code_region(module, {.base_address = 0U, .size = original_bytes.size()}));
    CHECK_FALSE(is_executable_code_region(module, {.base_address = address, .size = 0U}));
    CHECK(is_executable_code_region(module,
        {.base_address = region_base + region.RegionSize - 1U, .size = 1U}));
    CHECK_FALSE(is_executable_code_region(module,
        {.base_address = region_base + region.RegionSize - 1U, .size = 2U}));
    CHECK_FALSE(is_executable_code_region(module,
        {.base_address = region_base + region.RegionSize, .size = 1U}));
    CHECK_FALSE(is_executable_code_region(module,
        {.base_address = address, .size = std::numeric_limits<std::size_t>::max()}));

    const auto* const other_module = GetModuleHandleW(L"kernel32.dll");
    REQUIRE(other_module != nullptr);
    REQUIRE(other_module != module);
    CHECK_FALSE(is_executable_code_region(other_module,
        {.base_address = address, .size = original_bytes.size()}));

    MEMORY_BASIC_INFORMATION data_region{};
    REQUIRE(VirtualQuery(writable_data.data(), &data_region, sizeof(data_region)) ==
            sizeof(data_region));
    REQUIRE(data_region.AllocationBase == module);
    CHECK_FALSE(is_executable_code_region(module,
        {.base_address = std::bit_cast<std::uintptr_t>(writable_data.data()),
            .size = writable_data.size()}));
}
#endif
} // namespace fallout_gamebryo::tests
