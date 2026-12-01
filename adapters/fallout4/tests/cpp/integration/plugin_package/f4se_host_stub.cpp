#include "f4se_host_stub.hpp"

#include "common/tests/native/virtual_allocation.hpp"
#include "probe_assert.hpp"

#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

namespace fallout4_adapter::package_probe {
namespace {

using inputnext::adapters::native::testing::ScopedVirtualAllocation;

struct ProbeMessagingInterface {
    std::uint32_t interface_version{1U};
    bool (*register_listener)(std::uint32_t, const char*, void*){};
    bool (*dispatch)(std::uint32_t, std::uint32_t, void*, std::uint32_t, const char*){};
    void* (*get_event_dispatcher)(std::uint32_t){};
};

struct ProbeTrampolineInterface {
    std::uint32_t interface_version{1U};
    void* (*allocate_from_branch_pool)(std::uint32_t, std::size_t){};
    void* (*allocate_from_local_pool)(std::uint32_t, std::size_t){};
};

constexpr std::uint32_t k_messaging_interface_id = 1U;
constexpr std::uint32_t k_trampoline_interface_id = 7U;

struct ProbeInterfaceBag {
    ProbeMessagingInterface messaging{};
    ProbeTrampolineInterface trampoline{};
    bool expose_messaging{true};
    bool expose_trampoline{true};
};

ProbeInterfaceBag& active_interface_bag() noexcept {
    static ProbeInterfaceBag bag{};
    return bag;
}

void* stub_query_interface(std::uint32_t id) noexcept {
    auto& bag = active_interface_bag();
    if (id == k_messaging_interface_id && bag.expose_messaging) {
        return &bag.messaging;
    }
    if (id == k_trampoline_interface_id && bag.expose_trampoline) {
        return &bag.trampoline;
    }
    return nullptr;
}

std::uint32_t stub_get_plugin_handle() noexcept {
    return 1U;
}

std::uint32_t stub_get_release_index() noexcept {
    return 0U;
}

const void* stub_get_plugin_info(const char* /*name*/) noexcept {
    return nullptr;
}

const char* stub_get_save_folder_name() noexcept {
    return "Fallout4";
}

bool stub_register_listener(std::uint32_t /*listener*/,
    const char* /*sender*/,
    void* /*handler*/) noexcept {
    return false;
}

bool stub_dispatch(std::uint32_t /*sender*/,
    std::uint32_t /*message_type*/,
    void* /*data*/,
    std::uint32_t /*data_len*/,
    const char* /*receiver*/) noexcept {
    return false;
}

void* stub_get_event_dispatcher(std::uint32_t /*dispatcher_id*/) noexcept {
    return nullptr;
}

void* stub_allocate_pool(std::uint32_t /*plugin*/, std::size_t /*bytes*/) noexcept {
    return nullptr;
}

} // namespace

ProbeF4seInterface make_ae_load_host() noexcept {
    return ProbeF4seInterface{
        .f4se_version = pack_f4se_version({.major = 0U, .minor = 7U, .patch = 9U}),
        .runtime_version = pack_f4se_version({.major = 1U, .minor = 11U, .patch = 240U}),
        .query_interface = stub_query_interface,
        .get_plugin_handle = stub_get_plugin_handle,
        .get_release_index = stub_get_release_index,
        .get_plugin_info = stub_get_plugin_info,
        .get_save_folder_name = stub_get_save_folder_name,
    };
}

ScopedInterfaceConfig::ScopedInterfaceConfig(const InterfaceExpectation& expectation) noexcept {
    active_interface_bag() = ProbeInterfaceBag{
        .messaging =
            ProbeMessagingInterface{
                .interface_version = expectation.messaging_version,
                .register_listener = stub_register_listener,
                .dispatch = stub_dispatch,
                .get_event_dispatcher = stub_get_event_dispatcher,
            },
        .trampoline =
            ProbeTrampolineInterface{
                .interface_version = expectation.trampoline_version,
                .allocate_from_branch_pool = stub_allocate_pool,
                .allocate_from_local_pool = stub_allocate_pool,
            },
        .expose_messaging = expectation.has_messaging,
        .expose_trampoline = expectation.has_trampoline,
    };
}

ScopedInterfaceConfig::~ScopedInterfaceConfig() {
    active_interface_bag() = ProbeInterfaceBag{};
}

struct GuardedOgHost::GuardedRegion {
    GuardedRegion(std::size_t size, DWORD protect) : allocation(size, protect) {}

    ScopedVirtualAllocation allocation;
};

GuardedOgHost::GuardedOgHost(HostVersionSpec versions) {
    SYSTEM_INFO system_info{};
    GetSystemInfo(&system_info);
    probe_require(system_info.dwPageSize >= sizeof(Og06xF4seInterface),
        "Unexpected OS page size for guarded OG interface");
    const std::size_t page_size = system_info.dwPageSize;
    auto region =
        std::make_unique<GuardedRegion>(page_size * 2U, static_cast<DWORD>(PAGE_READWRITE));
    const auto& mapping = region->allocation;
    probe_require(mapping.data() != nullptr, "VirtualAlloc failed for guarded OG F4SE interface");
    probe_require(mapping.protect({.offset = page_size, .size = page_size}, PAGE_NOACCESS),
        "VirtualProtect failed for OG guard page");

    auto* const guard_page = mapping.data() + page_size;
    iface_ = reinterpret_cast<Og06xF4seInterface*>(guard_page - sizeof(Og06xF4seInterface));
    *iface_ = Og06xF4seInterface{
        .f4se_version = pack_f4se_version(versions.f4se),
        .runtime_version = pack_f4se_version(versions.runtime),
        .query_interface = stub_query_interface,
        .get_plugin_handle = stub_get_plugin_handle,
        .get_release_index = stub_get_release_index,
        .get_plugin_info = stub_get_plugin_info,
    };
    region_ = std::move(region);
}

GuardedOgHost::~GuardedOgHost() = default;

const F4SE::LoadInterface* GuardedOgHost::as_load() const noexcept {
    return reinterpret_cast<const F4SE::LoadInterface*>(iface_);
}

} // namespace fallout4_adapter::package_probe
