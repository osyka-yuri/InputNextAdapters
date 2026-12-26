#include "diagnostics.hpp"

#include <Windows.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <ios>
#include <mutex>
#include <string_view>

namespace fallout_new_vegas {
namespace {
std::mutex log_mutex;
std::filesystem::path log_path;
} // namespace

void initialize_diagnostics(const std::filesystem::path& directory) {
    const std::scoped_lock lock(log_mutex);
    log_path = directory / "InputNextFalloutNewVegas.log";
}

void log(std::string_view message) noexcept {
    try {
        const std::scoped_lock lock(log_mutex);
        if (log_path.empty()) {
            return;
        }
        std::ofstream stream(log_path, std::ios::app);
        if (!stream) {
            return;
        }
        const auto now = std::chrono::system_clock::now().time_since_epoch();
        const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(now).count();
        stream << seconds << " " << message << '\n';
    } catch (...) {
        OutputDebugStringA("InputNext Fallout New Vegas: diagnostic logging failed.\n");
    }
}

} // namespace fallout_new_vegas
