#include "documents_isolation.hpp"
#include "f4se_host_stub.hpp"
#include "plugin_module.hpp"
#include "probe_assert.hpp"
#include "probe_metadata.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>
#include <string_view>

namespace {

using namespace fallout4_adapter::package_probe;

struct ExpectedPluginIdentity {
    std::string_view name;
    std::uint32_t packed_version{};
    std::string log_banner;
};

struct QueryAcceptanceCase {
    ProbeF4seInterface host;
    const char* failure_message{};
};

struct GuardedOgLoadCase {
    VersionTuple f4se_version;
    std::string_view expected_f4se_log;
};

void verify_query_acceptance(ProbePluginModule::QueryFunction query,
    const QueryAcceptanceCase& test_case,
    const ExpectedPluginIdentity& expected) {
    ProbePluginInfo info{};
    auto* const info_ptr = reinterpret_cast<F4SE::PluginInfo*>(&info);
    probe_require(query(as_query_interface(test_case.host), info_ptr) && info.info_version == 1U &&
                      info.name != nullptr && std::string_view{info.name} == expected.name &&
                      info.version == expected.packed_version,
        test_case.failure_message);
}

void verify_pre_init_query_and_abi(const std::filesystem::path& path,
    const ExpectedPluginIdentity& expected) {
    {
        const ProbePluginModule module{path};
        patch_plugin_documents_import(module.native_handle());
        const auto query = module.resolve_query();
        const auto load = module.resolve_load();
        probe_require(module.has_export("F4SEPlugin_Version"), "F4SEPlugin_Version is missing");

        ProbePluginInfo info{};
        auto* const info_ptr = reinterpret_cast<F4SE::PluginInfo*>(&info);
        probe_require(!query(nullptr, nullptr), "Plugin Query accepted null pointers");
        probe_require(!query(nullptr, info_ptr), "Plugin Query accepted a null interface");
        probe_require(!load(nullptr), "Plugin accepted a missing F4SE interface");

        const std::array<QueryAcceptanceCase, 3U> accepted_cases{
            QueryAcceptanceCase{
                .host = {.f4se_version =
                             pack_f4se_version({.major = 0U, .minor = 6U, .patch = 22U}),
                    .runtime_version =
                        pack_f4se_version({.major = 1U, .minor = 10U, .patch = 163U})},
                .failure_message = "Plugin Query rejected valid OG 1.10.163 + F4SE 0.6.22 host or "
                                   "misreported metadata",
            },
            QueryAcceptanceCase{
                .host = {.f4se_version =
                             pack_f4se_version({.major = 0U, .minor = 6U, .patch = 23U}),
                    .runtime_version =
                        pack_f4se_version({.major = 1U, .minor = 10U, .patch = 163U})},
                .failure_message = "Plugin Query rejected valid OG 1.10.163 + F4SE 0.6.23 host or "
                                   "misreported metadata",
            },
            QueryAcceptanceCase{
                .host = {.f4se_version = pack_f4se_version({.major = 0U, .minor = 7U, .patch = 9U}),
                    .runtime_version =
                        pack_f4se_version({.major = 1U, .minor = 11U, .patch = 240U})},
                .failure_message = "Plugin Query rejected valid AE 1.11.240 + F4SE 0.7.9 host or "
                                   "misreported metadata",
            },
        };
        for (const auto& test_case : accepted_cases) {
            verify_query_acceptance(query, test_case, expected);
        }

        const std::array<QueryAcceptanceCase, 5U> rejected_cases{
            QueryAcceptanceCase{
                .host = {.f4se_version =
                             pack_f4se_version({.major = 0U, .minor = 6U, .patch = 23U}),
                    .runtime_version =
                        pack_f4se_version({.major = 1U, .minor = 10U, .patch = 163U}),
                    .is_editor = 1U},
                .failure_message =
                    "Plugin failed to soft-reject Creation Kit editor host before F4SE::Init",
            },
            QueryAcceptanceCase{
                .host = {.f4se_version = pack_f4se_version({.major = 0U, .minor = 7U, .patch = 2U}),
                    .runtime_version =
                        pack_f4se_version({.major = 1U, .minor = 10U, .patch = 984U})},
                .failure_message = "Plugin accepted unsupported NG 1.10.984 runtime",
            },
            QueryAcceptanceCase{
                .host = {.f4se_version =
                             pack_f4se_version({.major = 0U, .minor = 6U, .patch = 21U}),
                    .runtime_version =
                        pack_f4se_version({.major = 1U, .minor = 10U, .patch = 163U})},
                .failure_message = "Plugin accepted pre-0.6.22 F4SE on OG",
            },
            QueryAcceptanceCase{
                .host = {.f4se_version = pack_f4se_version({.major = 0U, .minor = 7U, .patch = 8U}),
                    .runtime_version =
                        pack_f4se_version({.major = 1U, .minor = 11U, .patch = 240U})},
                .failure_message = "Plugin accepted pre-0.7.9 F4SE on AE",
            },
            QueryAcceptanceCase{
                .host = {.f4se_version = pack_f4se_version({.major = 0U, .minor = 8U, .patch = 0U}),
                    .runtime_version =
                        pack_f4se_version({.major = 1U, .minor = 11U, .patch = 240U})},
                .failure_message = "Plugin accepted out-of-contract F4SE 0.8.0 on AE",
            },
        };
        for (const auto& test_case : rejected_cases) {
            probe_require(!query(as_query_interface(test_case.host), info_ptr) &&
                              !load(as_load_interface(test_case.host)),
                test_case.failure_message);
        }

        probe_require(!is_module_loaded(L"inputnext_runtime.dll"),
            "Rejected pre-init plugin startup loaded the runtime");
    }
    probe_require(!is_module_loaded(path.c_str()),
        "Rejected pre-init plugin startup retained the plugin module");
}

void verify_rejected_ae_interfaces(const std::filesystem::path& path) {
    struct InterfaceCase {
        InterfaceExpectation expectation;
        const char* failure_message{};
    };

    const auto ae_load_host = make_ae_load_host();
    const std::array<InterfaceCase, 4U> cases{
        InterfaceCase{.expectation = {.has_messaging = false},
            .failure_message = "Plugin Load accepted null messaging interface"},
        InterfaceCase{.expectation = {.messaging_version = 2U},
            .failure_message = "Plugin Load accepted v2 messaging interface"},
        InterfaceCase{.expectation = {.has_trampoline = false},
            .failure_message = "Plugin Load accepted null trampoline interface"},
        InterfaceCase{.expectation = {.trampoline_version = 2U},
            .failure_message = "Plugin Load accepted v2 trampoline interface"},
    };
    for (const auto& test_case : cases) {
        {
            const ScopedInterfaceConfig config{test_case.expectation};
            const ProbePluginModule module{path};
            patch_plugin_documents_import(module.native_handle());
            const auto load = module.resolve_load();
            probe_require(!load(as_load_interface(ae_load_host)), test_case.failure_message);
            probe_require(!is_module_loaded(L"inputnext_runtime.dll"),
                "Rejected Load interface loaded inputnext_runtime.dll");
        }
        probe_require(!is_module_loaded(path.c_str()),
            "Rejected Load interface retained the plugin module");
    }
}

struct LoadProbeExpectation {
    std::string_view expected_runtime_log;
    std::string_view expected_f4se_log;
    const char* unexpected_success_msg{};
    const char* runtime_loaded_msg{};
    const char* plugin_retained_msg{};
    const char* log_mismatch_msg{};
};

void run_load_expecting_log(const std::filesystem::path& path,
    const ScopedIsolatedF4seDocuments& isolated_docs,
    const ExpectedPluginIdentity& expected,
    const F4SE::LoadInterface* host_interface,
    const LoadProbeExpectation& expectation) {
    isolated_docs.clear_log();
    {
        const ScopedInterfaceConfig config{InterfaceExpectation{}};
        const ProbePluginModule module{path};
        patch_plugin_documents_import(module.native_handle());
        const auto load = module.resolve_load();
        probe_require(!load(host_interface), expectation.unexpected_success_msg);
        probe_require(!is_module_loaded(L"inputnext_runtime.dll"), expectation.runtime_loaded_msg);
    }
    probe_require(!is_module_loaded(path.c_str()), expectation.plugin_retained_msg);

    const std::string log = isolated_docs.read_log();
    probe_require(log.contains(expected.log_banner) &&
                      log.contains(expectation.expected_runtime_log) &&
                      log.contains(expectation.expected_f4se_log),
        expectation.log_mismatch_msg);
}

void verify_guarded_og_load(const std::filesystem::path& path,
    const ScopedIsolatedF4seDocuments& isolated_docs,
    const ExpectedPluginIdentity& expected,
    const GuardedOgLoadCase& test_case) {
    // Full F4SEPlugin_Load on OG 1.10.163 + F4SE 0.6.x abutting an OS guard page directly after
    // GetPluginInfo.
    const GuardedOgHost og_guarded{HostVersionSpec{
        .f4se = test_case.f4se_version,
        .runtime = {.major = 1U, .minor = 10U, .patch = 163U},
    }};
    run_load_expecting_log(path,
        isolated_docs,
        expected,
        og_guarded.as_load(),
        {
            .expected_runtime_log = "Runtime: 1.10.163.0",
            .expected_f4se_log = test_case.expected_f4se_log,
            .unexpected_success_msg =
                "Full OG F4SEPlugin_Load unexpectedly succeeded on non-game probe executable",
            .runtime_loaded_msg = "Failed OG F4SEPlugin_Load loaded inputnext_runtime.dll",
            .plugin_retained_msg = "Failed OG F4SEPlugin_Load retained the plugin module",
            .log_mismatch_msg =
                "OG F4SEPlugin_Load log did not record expected plugin, runtime, and F4SE versions",
        });
}

void verify_ae_load(const std::filesystem::path& path,
    const ScopedIsolatedF4seDocuments& isolated_docs,
    const ExpectedPluginIdentity& expected) {
    // Full F4SEPlugin_Load on AE 1.11.240 + F4SE 0.7.9 with full interface table.
    const auto ae_load_host = make_ae_load_host();
    run_load_expecting_log(path,
        isolated_docs,
        expected,
        as_load_interface(ae_load_host),
        {
            .expected_runtime_log = "Runtime: 1.11.240.0",
            .expected_f4se_log = "F4SE: 0.7.9.0",
            .unexpected_success_msg =
                "Full AE F4SEPlugin_Load unexpectedly succeeded on non-game probe executable",
            .runtime_loaded_msg = "Failed AE F4SEPlugin_Load loaded inputnext_runtime.dll",
            .plugin_retained_msg = "Failed AE F4SEPlugin_Load retained the plugin module",
            .log_mismatch_msg =
                "AE F4SEPlugin_Load log did not record expected plugin, runtime, and F4SE versions",
        });
}

} // namespace

extern "C" int wmain(int argc, wchar_t* const* argv) try {
    namespace metadata = fallout4_package_probe_metadata;

    probe_require(argc == 2, "Expected the absolute path to InputNextFallout4.dll");
    const std::filesystem::path path{argv[1]};
    probe_require(path.is_absolute(), "Plugin path must be absolute");
    probe_require(!is_module_loaded(L"inputnext_runtime.dll"),
        "The package probe must start without an InputNext runtime");

    ScopedIsolatedF4seDocuments isolated_docs{metadata::plugin_name};
    const ExpectedPluginIdentity expected{
        .name = metadata::plugin_name,
        .packed_version = pack_f4se_version(VersionTuple{
            .major = metadata::plugin_version_major,
            .minor = metadata::plugin_version_minor,
            .patch = metadata::plugin_version_patch,
        }),
        .log_banner = std::string{metadata::plugin_name} + " v" +
                      std::to_string(metadata::plugin_version_major) + "." +
                      std::to_string(metadata::plugin_version_minor) + "." +
                      std::to_string(metadata::plugin_version_patch),
    };

    verify_pre_init_query_and_abi(path, expected);
    verify_rejected_ae_interfaces(path);
    verify_guarded_og_load(path,
        isolated_docs,
        expected,
        {.f4se_version = {.major = 0U, .minor = 6U, .patch = 22U},
            .expected_f4se_log = "F4SE: 0.6.22.0"});
    verify_guarded_og_load(path,
        isolated_docs,
        expected,
        {.f4se_version = {.major = 0U, .minor = 6U, .patch = 23U},
            .expected_f4se_log = "F4SE: 0.6.23.0"});
    verify_ae_load(path, isolated_docs, expected);

    isolated_docs.cleanup();
    return 0;
} catch (const std::exception& error) {
    static_cast<void>(std::fputs(error.what(), stderr));
    static_cast<void>(std::fputc('\n', stderr));
    return 1;
} catch (...) {
    static_cast<void>(std::fputs("Unexpected plugin package probe failure\n", stderr));
    return 1;
}
