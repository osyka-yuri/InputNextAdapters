#pragma once

#include <filesystem>

namespace F4SE {
class LoadInterface;
class QueryInterface;
struct PluginInfo;
} // namespace F4SE

namespace fallout4_adapter::package_probe {

class ProbePluginModule final {
public:
    using QueryFunction = bool (*)(const F4SE::QueryInterface*, F4SE::PluginInfo*);
    using LoadFunction = bool (*)(const F4SE::LoadInterface*);

    explicit ProbePluginModule(const std::filesystem::path& path);
    ~ProbePluginModule();

    ProbePluginModule(const ProbePluginModule&) = delete;
    ProbePluginModule& operator=(const ProbePluginModule&) = delete;
    ProbePluginModule(ProbePluginModule&&) = delete;
    ProbePluginModule& operator=(ProbePluginModule&&) = delete;

    [[nodiscard]] void* native_handle() const noexcept { return handle_; }

    [[nodiscard]] QueryFunction resolve_query() const;
    [[nodiscard]] LoadFunction resolve_load() const;
    [[nodiscard]] bool has_export(const char* name) const noexcept;

private:
    void* handle_{};
};

[[nodiscard]] bool is_module_loaded(const wchar_t* module_name_or_path) noexcept;

} // namespace fallout4_adapter::package_probe
