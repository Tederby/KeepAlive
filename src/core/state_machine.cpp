#include "core/state_machine.hpp"

#include <algorithm>

namespace keepalive::core {

std::string FormatCountdownMmSs(int total_seconds) {
    const int clamped = std::max(0, total_seconds);
    const int mins = clamped / 60;
    const int secs = clamped % 60;
    std::string m = std::to_string(mins);
    if (m.size() < 2) {
        m.insert(m.begin(), '0');
    }
    std::string s = std::to_string(secs);
    if (s.size() < 2) {
        s.insert(s.begin(), '0');
    }
    return m + ":" + s;
}

PolicyDecision EvaluatePolicy(const Config& cfg, const PolicyInput& input) {
    if (input.system_suspended) {
        return {false, PauseReason::SystemSuspend, ""};
    }

    if (input.manual_pause) {
        return {false, PauseReason::Manual, ""};
    }

    if (input.timed_pause_remaining_sec > 0) {
        return {false, PauseReason::TimedPause, FormatCountdownMmSs(input.timed_pause_remaining_sec)};
    }

    if (!input.matched_game_exe.empty()) {
        return {false, PauseReason::GameWhitelist, input.matched_game_exe};
    }

    if (cfg.auto_pause_on_fullscreen_d3d && input.fullscreen_d3d_active) {
        return {false, PauseReason::FullscreenD3D, ""};
    }

    if (!input.power.on_ac_power) {
        if (!cfg.allow_on_battery) {
            return {false, PauseReason::BatteryDC, ""};
        }
        if (input.power.battery_present &&
            input.power.battery_percent >= 0 &&
            input.power.battery_percent < cfg.battery_pause_below_percent) {
            return {
                false,
                PauseReason::BatteryLow,
                std::to_string(input.power.battery_percent) + "%"
            };
        }
    }

    return {true, PauseReason::None, ""};
}

std::string FormatStatusText(const PolicyDecision& decision, uint32_t core_count) {
    if (decision.active) {
        return "Active - " + std::to_string(core_count) + "/" + std::to_string(core_count) + " cores";
    }

    switch (decision.reason) {
        case PauseReason::SystemSuspend:
            return "Paused: Suspending";
        case PauseReason::Manual:
            return "Paused: Manual";
        case PauseReason::TimedPause:
            return "Paused: Timed (" + decision.detail + ")";
        case PauseReason::GameWhitelist:
            return "Paused: Game (" + decision.detail + ")";
        case PauseReason::FullscreenD3D:
            return "Paused: Fullscreen";
        case PauseReason::BatteryDC:
            return "Paused: Battery";
        case PauseReason::BatteryLow:
            return "Paused: Low Battery (" + decision.detail + ")";
        case PauseReason::None:
        default:
            return "Paused";
    }
}

} // namespace keepalive::core
