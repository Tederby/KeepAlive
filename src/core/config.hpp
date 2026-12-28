#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace keepalive::core {

enum class WorkloadMode {
    Continuous,
    Relax,
    Pulsed
};

struct Config {
    WorkloadMode workload_mode = WorkloadMode::Continuous;
    int poll_interval_ms = 300;
    bool auto_pause_on_fullscreen_d3d = true;
    bool allow_on_battery = false;
    int battery_pause_below_percent = 25;
    bool start_minimized = false;
    bool enable_hotkey = false;
    std::vector<std::string> game_whitelist;
};

Config DefaultConfig();

std::string ToLowerAscii(std::string_view text);
std::string WorkloadModeToString(WorkloadMode mode);
WorkloadMode WorkloadModeFromString(std::string_view text);

bool AddWhitelistEntry(Config& cfg, std::string_view entry);
bool RemoveWhitelistEntry(Config& cfg, std::string_view entry);

std::string SerializeConfig(const Config& cfg);
bool ParseConfig(std::string_view json_text, Config& out_cfg, std::string* error_msg = nullptr);

bool LoadOrCreateConfig(
    const std::filesystem::path& path,
    Config& out_cfg,
    bool* created_new = nullptr,
    std::string* error_msg = nullptr);

bool SaveConfig(
    const std::filesystem::path& path,
    const Config& cfg,
    std::string* error_msg = nullptr);

} // namespace keepalive::core
