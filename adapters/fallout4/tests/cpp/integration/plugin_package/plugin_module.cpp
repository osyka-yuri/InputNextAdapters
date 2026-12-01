#include "plugin_module.hpp"

#include <Windows.h>

#include <filesystem>
#include <stdexcept>
#include <system_error>

namespace fallout4_adapter::package_probe {

ProbePluginModule::ProbePluginModule(const std::filesystem::path& path)
    : handle_(LoadLibraryExW(path.c_str(),
          nullptr,
          LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)) {
    if (handle_ == nullptr) {
        throw std::system_error{static_cast<int>(GetLastError()),
            std::system_category(),
            "Plugin or one of its dependencies could not be loaded"};
    }
}

ProbePluginModule::~ProbePluginModule() {
    if (handle_ != nullptr) {
        static_cast<void>(FreeLibrary(static_cast<HMODULE>(handle_)));
    }
}

ProbePluginModule::QueryFunction ProbePluginModule::resolve_query() const {
    const auto query = reinterpret_cast<QueryFunction>(
        GetProcAddress(static_cast<HMODULE>(handle_), "F4SEPlugin_Query"));
    if (query == nullptr) {
        throw std::runtime_error{"F4SEPlugin_Query is missing"};
    }
    return query;
}

ProbePluginModule::LoadFunction ProbePluginModule::resolve_load() const {
    const auto load = reinterpret_cast<LoadFunction>(
        GetProcAddress(static_cast<HMODULE>(handle_), "F4SEPlugin_Load"));
    if (load == nullptr) {
        throw std::runtime_error{"F4SEPlugin_Load is missing"};
    }
    return load;
}

bool ProbePluginModule::has_export(const char* name) const noexcept {
    return GetProcAddress(static_cast<HMODULE>(handle_), name) != nullptr;
}

bool is_module_loaded(const wchar_t* module_name_or_path) noexcept {
    return GetModuleHandleW(module_name_or_path) != nullptr;
}

} // namespace fallout4_adapter::package_probe
