#include "diagnostics.hpp"

#include "live_probes.hpp"

#include <fallout_gamebryo/model.hpp>

#include <Windows.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <mutex>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

namespace fallout3_adapter {
namespace {
constexpr std::uintmax_t max_log_bytes = std::uintmax_t{8} * 1024U * 1024U;

std::mutex log_mutex;
std::filesystem::path log_path;
bool open_failure_reported{};
bool write_failure_reported{};
bool size_cap_reported{};
} // namespace

void initialize_diagnostics(const std::filesystem::path& directory) {
    const std::scoped_lock lock(log_mutex);
    log_path = directory / L"InputNextFallout3.log";
    open_failure_reported = false;
    write_failure_reported = false;
    size_cap_reported = false;
}

void log(std::string_view message) noexcept {
    try {
        const std::scoped_lock lock(log_mutex);
        if (log_path.empty()) {
            return;
        }
        std::error_code size_error;
        const auto current_size = std::filesystem::file_size(log_path, size_error);
        const bool capped = !size_error && current_size >= max_log_bytes;
        if (capped && std::exchange(size_cap_reported, true)) {
            return;
        }
        std::ofstream stream(log_path, std::ios::app);
        if (!stream) {
            if (!std::exchange(open_failure_reported, true)) {
                OutputDebugStringA(
                    "InputNext Fallout 3: diagnostic log file could not be opened.\r\n");
            }
            return;
        }
        const auto now = std::chrono::system_clock::now().time_since_epoch();
        const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(now).count();
        stream << seconds << ' '
               << (capped ? "diagnostic log size limit reached; suppressing further entries"
                          : message)
               << '\n';
        stream.flush();
        if (!stream && !std::exchange(write_failure_reported, true)) {
            OutputDebugStringA(
                "InputNext Fallout 3: diagnostic log entry could not be written.\r\n");
        }
    } catch (...) {
        OutputDebugStringA("InputNext Fallout 3: diagnostic logging failed.\r\n");
    }
}

void log_attack_probe(std::uint64_t frame,
    std::uint32_t anim_group,
    std::uint32_t weapon_id,
    std::int32_t loaded_ammo,
    bool succeeded) noexcept {
    try {
        log(std::format("probe attack frame={} anim-group={} weapon={:08X} ammo={} ret={}",
            frame,
            anim_group,
            weapon_id,
            loaded_ammo,
            succeeded ? 1 : 0));
    } catch (...) {
        log("attack probe diagnostics could not be formatted");
    }
}

void log_ammo_probe(std::uint64_t frame,
    std::uint32_t weapon_id,
    std::uint32_t before,
    std::uint32_t after) noexcept {
    try {
        log(std::format("probe ammo frame={} weapon={:08X} before={} after={}",
            frame,
            weapon_id,
            before,
            after));
    } catch (...) {
        log("ammo probe diagnostics could not be formatted");
    }
}

void log_live_probes(const fallout_gamebryo::Observation& current,
    const LiveProbes& probes,
    const std::optional<fallout_gamebryo::Observation>& previous,
    const std::optional<LiveProbes>& previous_probes) noexcept {
    if (previous && previous_probes && *previous_probes == probes &&
        previous->mode == current.mode && previous->menu == current.menu &&
        previous->focused == current.focused && previous->alive == current.alive &&
        previous->weapon.drawn == current.weapon.drawn &&
        previous->weapon.ready == current.weapon.ready && previous->aiming == current.aiming) {
        return;
    }
    try {
        const auto health_current = current.health ? current.health->current : -1.0F;
        const auto health_maximum = current.health ? current.health->maximum : -1.0F;
        const auto loaded_ammo = current.weapon.loaded_ammo
                                     ? static_cast<std::int32_t>(*current.weapon.loaded_ammo)
                                     : -1;
        log(std::format(
            "probe state frame={} pl={} mode={} menu={} foc={} alive={} hp={:.1f}/{:.1f} "
            "drawn={} ready={} aim={} p5a8={:02X} p5a9={:02X} cc-state={} anim-action={} ammo={}",
            current.frame,
            probes.proc_level,
            static_cast<std::uint32_t>(current.mode),
            static_cast<std::uint32_t>(current.menu),
            current.focused ? 1 : 0,
            current.alive ? 1 : 0,
            health_current,
            health_maximum,
            current.weapon.drawn ? 1 : 0,
            current.weapon.ready ? 1 : 0,
            current.aiming ? 1 : 0,
            probes.player_5a8,
            probes.player_5a9,
            probes.cc_state,
            probes.anim_action,
            loaded_ammo));
    } catch (...) {
        log("state probe diagnostics could not be formatted");
    }
}
} // namespace fallout3_adapter
