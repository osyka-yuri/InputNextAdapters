#pragma once

#include <filesystem>
#include <string_view>

namespace fallout_new_vegas {

void initialize_diagnostics(const std::filesystem::path& directory);
void log(std::string_view message) noexcept;
} // namespace fallout_new_vegas
