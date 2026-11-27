#pragma once

#include "core/config.hpp"

#include <cstdint>
#include <string>

namespace keepalive::core {

enum class PauseReason {
    None,
    SystemSuspend,
    Manual,
    TimedPause,
    GameWhitelist,
    FullscreenD3D,
    BatteryDC,
    BatteryLow
};

struct PowerSnapshot {
    bool on_ac_power = true;
    int battery_percent = 100;
    bool battery_present = false;
};

struct PolicyInput {
    bool system_suspended = false;
    bool manual_pause = false;
    int timed_pause_remaining_sec = 0;
    std::string matched_game_exe;
    bool fullscreen_d3d_active = false;
    PowerSnapshot power{};
};

struct PolicyDecision {
    bool active = false;
    PauseReason reason = PauseReason::None;
    std::string detail;

    bool operator==(const PolicyDecision& other) const = default;
};

std::string FormatCountdownMmSs(int total_seconds);
PolicyDecision EvaluatePolicy(const Config& cfg, const PolicyInput& input);
std::string FormatStatusText(const PolicyDecision& decision, uint32_t core_count);

} // namespace keepalive::core
