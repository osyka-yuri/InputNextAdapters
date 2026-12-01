#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace fallout4_adapter::package_probe {

class ScopedIsolatedF4seDocuments final {
public:
    explicit ScopedIsolatedF4seDocuments(std::string_view plugin_name);
    ~ScopedIsolatedF4seDocuments() noexcept;

    ScopedIsolatedF4seDocuments(const ScopedIsolatedF4seDocuments&) = delete;
    ScopedIsolatedF4seDocuments& operator=(const ScopedIsolatedF4seDocuments&) = delete;
    ScopedIsolatedF4seDocuments(ScopedIsolatedF4seDocuments&&) = delete;
    ScopedIsolatedF4seDocuments& operator=(ScopedIsolatedF4seDocuments&&) = delete;

    void clear_log() const;
    void cleanup();

    [[nodiscard]] const std::filesystem::path& log_path() const noexcept { return log_path_; }

    [[nodiscard]] std::string read_log() const;

private:
    std::filesystem::path root_dir_;
    std::filesystem::path log_path_;
    bool cleaned_up_{false};
};

void patch_plugin_documents_import(void* module_handle);

} // namespace fallout4_adapter::package_probe
