#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

namespace F4SE {
class LoadInterface;
class QueryInterface;
struct PluginInfo;
} // namespace F4SE

namespace fallout4_adapter::package_probe {

struct Og06xF4seInterface {
    std::uint32_t f4se_version{};
    std::uint32_t runtime_version{};
    std::uint32_t editor_version{};
    std::uint32_t is_editor{};
    void* (*query_interface)(std::uint32_t){};
    std::uint32_t (*get_plugin_handle)(){};
    std::uint32_t (*get_release_index)(){};
    const void* (*get_plugin_info)(const char*){};
};

struct ProbeF4seInterface {
    std::uint32_t f4se_version{};
    std::uint32_t runtime_version{};
    std::uint32_t editor_version{};
    std::uint32_t is_editor{};
    void* (*query_interface)(std::uint32_t){};
    std::uint32_t (*get_plugin_handle)(){};
    std::uint32_t (*get_release_index)(){};
    const void* (*get_plugin_info)(const char*){};
    const char* (*get_save_folder_name)(){};
};

static_assert(sizeof(Og06xF4seInterface) + sizeof(void*) == sizeof(ProbeF4seInterface));
static_assert(offsetof(ProbeF4seInterface, get_save_folder_name) == sizeof(Og06xF4seInterface));

struct ProbePluginInfo {
    std::uint32_t info_version{};
    const char* name{};
    std::uint32_t version{};
};

struct VersionTuple {
    std::uint16_t major{};
    std::uint16_t minor{};
    std::uint16_t patch{};
    std::uint16_t build{};
};

struct HostVersionSpec {
    VersionTuple f4se;
    VersionTuple runtime;
};

struct InterfaceExpectation {
    std::uint32_t messaging_version{1U};
    bool has_messaging{true};
    std::uint32_t trampoline_version{1U};
    bool has_trampoline{true};
};

[[nodiscard]] constexpr std::uint32_t pack_f4se_version(const VersionTuple& version) noexcept {
    return (static_cast<std::uint32_t>(version.major & 0xFFU) << 24U) |
           (static_cast<std::uint32_t>(version.minor & 0xFFU) << 16U) |
           (static_cast<std::uint32_t>(version.patch & 0xFFFU) << 4U) |
           static_cast<std::uint32_t>(version.build & 0xFU);
}

[[nodiscard]] inline const F4SE::QueryInterface* as_query_interface(
    const ProbeF4seInterface& iface) noexcept {
    return reinterpret_cast<const F4SE::QueryInterface*>(&iface);
}

[[nodiscard]] inline const F4SE::LoadInterface* as_load_interface(
    const ProbeF4seInterface& iface) noexcept {
    return reinterpret_cast<const F4SE::LoadInterface*>(&iface);
}

[[nodiscard]] ProbeF4seInterface make_ae_load_host() noexcept;

class ScopedInterfaceConfig final {
public:
    explicit ScopedInterfaceConfig(const InterfaceExpectation& expectation) noexcept;
    ~ScopedInterfaceConfig();

    ScopedInterfaceConfig(const ScopedInterfaceConfig&) = delete;
    ScopedInterfaceConfig& operator=(const ScopedInterfaceConfig&) = delete;
    ScopedInterfaceConfig(ScopedInterfaceConfig&&) = delete;
    ScopedInterfaceConfig& operator=(ScopedInterfaceConfig&&) = delete;
};

class GuardedOgHost final {
public:
    explicit GuardedOgHost(HostVersionSpec versions);
    ~GuardedOgHost();

    GuardedOgHost(const GuardedOgHost&) = delete;
    GuardedOgHost& operator=(const GuardedOgHost&) = delete;
    GuardedOgHost(GuardedOgHost&&) = delete;
    GuardedOgHost& operator=(GuardedOgHost&&) = delete;

    [[nodiscard]] const F4SE::LoadInterface* as_load() const noexcept;

private:
    struct GuardedRegion;

    std::unique_ptr<GuardedRegion> region_;
    Og06xF4seInterface* iface_{};
};

} // namespace fallout4_adapter::package_probe
