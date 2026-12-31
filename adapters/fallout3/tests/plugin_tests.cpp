#include "fose_sdk.hpp"
#include "support/test_runner.hpp"

#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace {
using Query = bool(__cdecl*)(const FOSEInterface*, PluginInfo*);
using Load = bool(__cdecl*)(const FOSEInterface*);

constexpr PluginHandle plugin_handle = 7;

struct Host {
    std::string directory;
    FOSEMessagingInterface::EventCallback listener{};
    std::size_t registrations{};
};

Host host;

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error{message};
    }
}

bool register_listener(PluginHandle handle,
    const char* sender,
    FOSEMessagingInterface::EventCallback listener) noexcept {
    if (handle != plugin_handle || sender == nullptr || std::string_view{sender} != "FOSE" ||
        listener == nullptr) {
        return false;
    }
    host.listener = listener;
    ++host.registrations;
    return true;
}

void* query_interface(UInt32 interface_id) noexcept {
    static FOSEMessagingInterface messaging{};
    messaging.version = FOSEMessagingInterface::kVersion;
    messaging.RegisterListener = register_listener;
    if (interface_id == kInterface_Messaging) {
        return &messaging;
    }
    return nullptr;
}

void send_message(UInt32 type) {
    FOSEMessagingInterface::Message message{.sender = "FOSE",
        .type = type,
        .dataLen = 0U,
        .data = nullptr};
    host.listener(&message);
}

std::uintmax_t log_size(const std::filesystem::path& path) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    return error ? 0U : size;
}

std::string log_since(const std::filesystem::path& path, std::uintmax_t offset) {
    std::ifstream input(path, std::ios::binary);
    input.seekg(static_cast<std::streamoff>(offset));
    return {std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
}

void write_fixture(const std::filesystem::path& path, std::string_view data) {
    std::ofstream output(path, std::ios::binary);
    output << data;
    output.close();
    require(static_cast<bool>(output), "Could not write a plugin load fixture");
}

FOSEInterface make_interface(UInt32 fose_version) noexcept {
    FOSEInterface fose{};
    fose.foseVersion = fose_version;
    fose.runtimeVersion = fallout3_adapter::native::supported_runtime_version;
    fose.QueryInterface = query_interface;
    fose.GetPluginHandle = [] {
        return plugin_handle;
    };
    fose.GetRuntimeDirectory = [] {
        return host.directory.c_str();
    };
    return fose;
}

void verify_compatibility(Query query, Load load) {
    PluginInfo info{};
    const auto valid = make_interface(fallout3_adapter::native::supported_fose_version);
    require(query(&valid, &info), "FOSE 1.3 beta 2 and Fallout 3 1.7.0.3 should be accepted");
    require(info.infoVersion == PluginInfo::kInfoVersion, "FOSE plugin info version match");
    require(info.name != nullptr && std::string_view{info.name} == "InputNextFallout3",
        "FOSE plugin name match");
    require(info.version == 1, "Plugin version match");

    const auto newer = make_interface(fallout3_adapter::native::fose_version(1, 4, 0));
    require(!query(&newer, &info) && !load(&newer), "Unverified FOSE versions must be rejected");

    const auto older = make_interface(fallout3_adapter::native::fose_version(1, 2, 2));
    require(!query(&older, &info) && !load(&older), "Older FOSE versions must be rejected");

    auto wrong_runtime = valid;
    wrong_runtime.runtimeVersion = fallout3_adapter::native::fose_version(1, 7, 0);
    require(!query(&wrong_runtime, &info) && !load(&wrong_runtime),
        "Unsupported Fallout runtimes must be rejected");

    auto editor = valid;
    editor.isEditor = 1;
    require(!query(&editor, &info) && !load(&editor), "The editor must be rejected");

    auto nogore = valid;
    nogore.isNogore = 1;
    require(!query(&nogore, &info) && !load(&nogore), "The nogore edition must be rejected");

    auto missing_dir = valid;
    missing_dir.GetRuntimeDirectory = nullptr;
    require(!query(&missing_dir, &info) && !load(&missing_dir),
        "Missing GetRuntimeDirectory must be rejected");

    auto missing_query = valid;
    missing_query.QueryInterface = nullptr;
    require(!query(&missing_query, &info) && !load(&missing_query),
        "Missing QueryInterface must be rejected");

    auto missing_handle = valid;
    missing_handle.GetPluginHandle = nullptr;
    require(!query(&missing_handle, &info) && !load(&missing_handle),
        "Missing GetPluginHandle must be rejected");

    require(!query(&valid, nullptr), "A null plugin info must be rejected");
    require(!query(nullptr, &info) && !load(nullptr), "A null FOSE interface must be rejected");
}

struct SettingsFixture {
    bool valid{true};
    bool enabled{true};
    bool audio_enabled{true};
    bool writable_log{true};
    std::string_view diagnostic;
};

SettingsFixture prepare_fixture(const std::filesystem::path& plugins,
    std::string_view mode,
    const std::filesystem::path& other_game_bank) {
    const auto ini = plugins / "InputNextFallout3.ini";
    const auto bank = plugins / "InputNextFallout3.audiohaptics";
    const auto log_path = plugins / "InputNextFallout3.log";
    if (mode != "missing-ini" && mode != "unreadable-ini") {
        std::filesystem::copy_file(std::filesystem::path{INPUTNEXT_FALLOUT3_INI_DIRECTORY} /
                                       "InputNextFallout3.ini",
            ini,
            std::filesystem::copy_options::overwrite_existing);
    }
    if (mode == "missing-ini") {
        std::error_code error;
        std::filesystem::remove(ini, error);
        return {.diagnostic = "InputNextFallout3.ini is missing. Using built-in defaults"};
    }
    if (mode == "invalid-ini") {
        write_fixture(ini, "[General]\nEnabled=true\n[Effects]\nBodyScale=nan\n");
        return {.valid = false,
            .diagnostic = "InputNextFallout3.ini:4 setting value is outside its supported range"};
    }
    if (mode == "unreadable-ini") {
        std::error_code error;
        std::filesystem::remove(ini, error);
        std::filesystem::create_directory(ini);
        return {.valid = false,
            .diagnostic = "InputNextFallout3.ini could not open configuration file"};
    }
    if (mode == "disabled-plugin") {
        write_fixture(ini, "[General]\nEnabled=false\nAllowKeyboardMouseWithGamepad=true\n");
        return {.enabled = false, .diagnostic = "plugin disabled by configuration"};
    }
    if (mode == "invalid-audio-bank") {
        write_fixture(bank, "invalid bank bytes\n");
        return {.diagnostic = "InputNextFallout3.audiohaptics failed bank validation"};
    }
    if (mode == "disabled-audio-bank") {
        write_fixture(bank, "invalid bank bytes\n");
        write_fixture(ini, "[Effects]\nAudioHapticsEnabled=false\n");
        return {.audio_enabled = false, .diagnostic = {}};
    }
    if (mode == "unreadable-audio-bank") {
        std::filesystem::create_directory(bank);
        return {.diagnostic = "could not read InputNextFallout3.audiohaptics"};
    }
    if (mode == "wrong-game-audio-bank") {
        std::filesystem::copy_file(other_game_bank,
            bank,
            std::filesystem::copy_options::overwrite_existing);
        return {.diagnostic = "InputNextFallout3.audiohaptics targets a different game"};
    }
    if (mode == "unwritable-log") {
        std::filesystem::create_directory(log_path);
        return {.writable_log = false, .diagnostic = {}};
    }
    return {};
}

void verify_startup_log(const SettingsFixture& settings,
    bool valid_runtime,
    std::string_view startup_log) {
    constexpr std::string_view banner = "InputNextFallout3 0.1.0 loaded through FOSE 1.3 beta 2";
    const auto first = startup_log.find(banner);
    require(first != std::string_view::npos &&
                startup_log.find(banner, first + banner.size()) == std::string_view::npos,
        "One process must write only one successful startup log entry");
    require(settings.diagnostic.empty() || startup_log.contains(settings.diagnostic),
        "The startup log must report the expected fixture diagnostic");
    require(startup_log.contains("25 audio haptic profiles available") ==
                (settings.valid && settings.enabled && settings.audio_enabled),
        "Built-in Fallout 3 audio haptic profiles must respect validity and AudioHapticsEnabled");
    require(settings.audio_enabled || !startup_log.contains(".audiohaptics"),
        "Disabled audio haptics must skip the external bank");
    if (!settings.enabled) {
        require(!startup_log.contains("inputnext_runtime.dll") &&
                    !startup_log.contains("native hooks"),
            "Disabled plugin must skip runtime load and hooks cleanly");
        require(!startup_log.contains("keyboard and mouse input alongside gamepad disabled"),
            "Disabled plugin must not report KB/M bypass as disabled separately");
    } else if (settings.valid && valid_runtime) {
        require(
            startup_log.contains("gameplay observation inactive because MainGameLoop hook failed"),
            "Fixture executable must reject Fallout 3 hooks and remain inactive safely");
    } else if (settings.valid) {
        require(startup_log.contains("inputnext_runtime.dll failed ABI validation"),
            "Missing runtime must be logged");
        require(!startup_log.contains("stealth lightbar"),
            "Stealth detection must not be bound before runtime validation succeeds");
    }
}
} // namespace

int main(int argc, const char* const* argv) {
    return inputnext::test::run_main("Fallout 3 plugin load tests", [&] -> int {
        require(argc == 6,
            "Expected plugin DLL, runtime DLL, game directory, scenario mode, and audio bank "
            "fixture");
        const auto game = std::filesystem::absolute(argv[3]);
        host.directory = game.string();
        const auto plugins = game / "Data" / "FOSE" / "Plugins";
        std::filesystem::create_directories(plugins);
        const auto log_path = plugins / "InputNextFallout3.log";
        const std::string_view mode{argv[4]};
        const auto settings = prepare_fixture(plugins, mode, argv[5]);
        const auto log_offset = settings.writable_log ? log_size(log_path) : 0U;

        const bool valid_runtime = mode != "missing-runtime";
        const auto runtime = game / "inputnext_runtime.dll";
        if (valid_runtime) {
            std::filesystem::copy_file(argv[2],
                runtime,
                std::filesystem::copy_options::overwrite_existing);
        }

        const auto plugin = std::filesystem::absolute(argv[1]);
        // FOSE keeps loaded plugins for the lifetime of the process.
        auto* const module = LoadLibraryW(plugin.c_str());
        if (module == nullptr) {
            throw std::runtime_error{"Failed to load InputNextFallout3 DLL"};
        }
        const auto query = reinterpret_cast<Query>(GetProcAddress(module, "FOSEPlugin_Query"));
        const auto load = reinterpret_cast<Load>(GetProcAddress(module, "FOSEPlugin_Load"));
        if (query == nullptr || load == nullptr) {
            throw std::runtime_error{"FOSE exports not found"};
        }
        verify_compatibility(query, load);

        const auto fose = make_interface(fallout3_adapter::native::supported_fose_version);
        require(load(&fose), "FOSE Load must register its messaging listener");
        require(load(&fose), "Repeated FOSE Load must remain successful");
        require(host.listener != nullptr && host.registrations == 1U,
            "Expected one messaging listener");

        send_message(FOSEMessagingInterface::kMessage_PostPostLoad);
        send_message(FOSEMessagingInterface::kMessage_PostPostLoad);
        if (settings.writable_log) {
            verify_startup_log(settings, valid_runtime, log_since(log_path, log_offset));
        } else {
            require(std::filesystem::is_directory(log_path),
                "An unwritable log directory must not be replaced");
        }

        const auto post_load_size = settings.writable_log ? log_size(log_path) : 0U;
        send_message(FOSEMessagingInterface::kMessage_LoadGame);
        send_message(FOSEMessagingInterface::kMessage_ExitToMainMenu);
        send_message(FOSEMessagingInterface::kMessage_ExitGame);
        send_message(FOSEMessagingInterface::kMessage_ExitGame_Console);
        send_message(FOSEMessagingInterface::kMessage_PostPostLoad);
        if (settings.writable_log) {
            require(log_size(log_path) == post_load_size,
                "Post-exit messages must not trigger duplicate initialization or log entries");
        }

        std::cout << "Fallout 3 plugin load test passed for mode: " << mode << "\n";
        return 0;
    });
}
