#include "core/config.hpp"
#include "core/state_machine.hpp"
#include "core/workload.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace keepalive::core;

namespace {

int g_passed = 0;

void Expect(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] Line " << line << ": " << expr << "\n";
        std::exit(1);
    }
    ++g_passed;
}

#define EXPECT(expr) Expect((expr), #expr, __LINE__)

void TestDefaultConfigAndWhitelistHelpers() {
    Config cfg = DefaultConfig();
    EXPECT(cfg.workload_mode == WorkloadMode::Continuous);
    EXPECT(cfg.poll_interval_ms == 300);
    EXPECT(cfg.auto_pause_on_fullscreen_d3d == true);
    EXPECT(cfg.allow_on_battery == false);
    EXPECT(cfg.battery_pause_below_percent == 25);
    EXPECT(cfg.start_minimized == false);
    EXPECT(cfg.enable_hotkey == false);
    EXPECT(cfg.game_whitelist.size() == 7);

    // Case-insensitive duplicate rejection and full-path basename extraction
    EXPECT(AddWhitelistEntry(cfg, "OSU!.EXE") == false);
    EXPECT(AddWhitelistEntry(cfg, "C:\\Games\\Valorant\\VALORANT-Win64-Shipping.exe") == true);
    EXPECT(cfg.game_whitelist.back() == "VALORANT-Win64-Shipping.exe");
    EXPECT(RemoveWhitelistEntry(cfg, "valorant-win64-shipping.exe") == true);
    EXPECT(RemoveWhitelistEntry(cfg, "nonexistent.exe") == false);

    std::cout << "[PASS] TestDefaultConfigAndWhitelistHelpers\n";
}

void TestConfigJsonRoundtripAndPartialParse() {
    Config original = DefaultConfig();
    original.workload_mode = WorkloadMode::Pulsed;
    original.poll_interval_ms = 250;
    original.auto_pause_on_fullscreen_d3d = false;
    original.allow_on_battery = true;
    original.battery_pause_below_percent = 30;
    original.start_minimized = true;
    original.enable_hotkey = true;
    AddWhitelistEntry(original, "Custom Game.exe");

    std::string json = SerializeConfig(original);
    Config parsed;
    std::string err;
    EXPECT(ParseConfig(json, parsed, &err));
    EXPECT(parsed.workload_mode == WorkloadMode::Pulsed);
    EXPECT(parsed.poll_interval_ms == 250);
    EXPECT(parsed.auto_pause_on_fullscreen_d3d == false);
    EXPECT(parsed.allow_on_battery == true);
    EXPECT(parsed.battery_pause_below_percent == 30);
    EXPECT(parsed.start_minimized == true);
    EXPECT(parsed.enable_hotkey == true);
    EXPECT(parsed.game_whitelist.size() == original.game_whitelist.size());
    EXPECT(parsed.game_whitelist.back() == "Custom Game.exe");

    // Relax mode serialization/deserialization roundtrip
    {
        Config relax_cfg = DefaultConfig();
        relax_cfg.workload_mode = WorkloadMode::Relax;
        std::string relax_json = SerializeConfig(relax_cfg);
        Config relax_parsed;
        EXPECT(ParseConfig(relax_json, relax_parsed, &err));
        EXPECT(relax_parsed.workload_mode == WorkloadMode::Relax);
        EXPECT(WorkloadModeToString(WorkloadMode::Relax) == "relax");
        EXPECT(WorkloadModeFromString("RELAX") == WorkloadMode::Relax);
    }

    // Partial JSON keeps defaults and clamps out-of-range values
    Config partial;
    EXPECT(ParseConfig("{\"poll_interval_ms\": 10, \"unknown_field\": [1, 2, true]}", partial, &err));
    EXPECT(partial.poll_interval_ms == 100);
    EXPECT(partial.allow_on_battery == false);
    EXPECT(partial.game_whitelist.size() == 7);

    // File LoadOrCreate + Save roundtrip in temp directory
    std::filesystem::path temp_path = std::filesystem::temp_directory_path() / "keepalive_test_config.json";
    std::error_code ec;
    std::filesystem::remove(temp_path, ec);

    bool created_new = false;
    Config disk_cfg;
    EXPECT(LoadOrCreateConfig(temp_path, disk_cfg, &created_new, &err));
    EXPECT(created_new == true);
    EXPECT(disk_cfg.game_whitelist.size() == 7);

    disk_cfg.allow_on_battery = true;
    EXPECT(SaveConfig(temp_path, disk_cfg, &err));
    std::filesystem::path temp_tmp_path = temp_path;
    temp_tmp_path += ".tmp";
    EXPECT(!std::filesystem::exists(temp_tmp_path, ec));

    Config reloaded;
    EXPECT(LoadOrCreateConfig(temp_path, reloaded, &created_new, &err));
    EXPECT(created_new == false);
    EXPECT(reloaded.allow_on_battery == true);

    // Malformed config returns false with error and populates safe defaults
    {
        std::ofstream bad(temp_path, std::ios::binary | std::ios::trunc);
        bad << "{ broken json";
    }
    Config fallback_cfg;
    err.clear();
    EXPECT(LoadOrCreateConfig(temp_path, fallback_cfg, &created_new, &err) == false);
    EXPECT(!err.empty());
    EXPECT(fallback_cfg.game_whitelist.size() == 7);

    std::filesystem::remove(temp_path, ec);
    std::cout << "[PASS] TestConfigJsonRoundtripAndPartialParse\n";
}

void TestStateMachinePriorities() {
    Config cfg = DefaultConfig();

    // AC idle -> Active
    {
        PolicyInput in;
        in.power.on_ac_power = true;
        PolicyDecision d = EvaluatePolicy(cfg, in);
        EXPECT(d.active == true);
        EXPECT(d.reason == PauseReason::None);
        EXPECT(FormatStatusText(d, 8) == "Active - 8/8 cores");
    }

    // System suspend overrides manual pause and everything else
    {
        PolicyInput in;
        in.system_suspended = true;
        in.manual_pause = true;
        in.timed_pause_remaining_sec = 900;
        in.matched_game_exe = "osu!.exe";
        PolicyDecision d = EvaluatePolicy(cfg, in);
        EXPECT(d.active == false);
        EXPECT(d.reason == PauseReason::SystemSuspend);
        EXPECT(FormatStatusText(d, 8) == "Paused: Suspending");
    }

    // Manual pause overrides timed pause and game whitelist
    {
        PolicyInput in;
        in.manual_pause = true;
        in.timed_pause_remaining_sec = 600;
        in.matched_game_exe = "osu!.exe";
        in.fullscreen_d3d_active = true;
        in.power.on_ac_power = false;
        PolicyDecision d = EvaluatePolicy(cfg, in);
        EXPECT(d.active == false);
        EXPECT(d.reason == PauseReason::Manual);
        EXPECT(FormatStatusText(d, 8) == "Paused: Manual");
    }

    // Timed pause overrides game whitelist & formats MM:SS
    {
        PolicyInput in;
        in.timed_pause_remaining_sec = 905;
        in.matched_game_exe = "osu!.exe";
        in.power.on_ac_power = true;
        PolicyDecision d = EvaluatePolicy(cfg, in);
        EXPECT(d.active == false);
        EXPECT(d.reason == PauseReason::TimedPause);
        EXPECT(d.detail == "15:05");
        EXPECT(FormatStatusText(d, 8) == "Paused: Timed (15:05)");
    }

    // Game whitelist beats fullscreen & battery
    {
        PolicyInput in;
        in.matched_game_exe = "osu!.exe";
        in.fullscreen_d3d_active = true;
        in.power.on_ac_power = false;
        PolicyDecision d = EvaluatePolicy(cfg, in);
        EXPECT(d.active == false);
        EXPECT(d.reason == PauseReason::GameWhitelist);
        EXPECT(d.detail == "osu!.exe");
        EXPECT(FormatStatusText(d, 8) == "Paused: Game (osu!.exe)");
    }

    // Instant resume when game exits on AC
    {
        PolicyInput in;
        in.matched_game_exe.clear();
        in.power.on_ac_power = true;
        PolicyDecision d = EvaluatePolicy(cfg, in);
        EXPECT(d.active == true);
        EXPECT(d.reason == PauseReason::None);
    }

    // Fullscreen D3D pauses only when enabled
    {
        PolicyInput in;
        in.fullscreen_d3d_active = true;
        in.power.on_ac_power = true;
        PolicyDecision d = EvaluatePolicy(cfg, in);
        EXPECT(d.active == false);
        EXPECT(d.reason == PauseReason::FullscreenD3D);
        EXPECT(FormatStatusText(d, 8) == "Paused: Fullscreen");

        cfg.auto_pause_on_fullscreen_d3d = false;
        PolicyDecision d2 = EvaluatePolicy(cfg, in);
        EXPECT(d2.active == true);
        cfg.auto_pause_on_fullscreen_d3d = true;
    }

    // Battery DC pauses by default; override honors low-battery threshold
    {
        PolicyInput in;
        in.power.on_ac_power = false;
        in.power.battery_present = true;
        in.power.battery_percent = 60;

        PolicyDecision d_default = EvaluatePolicy(cfg, in);
        EXPECT(d_default.active == false);
        EXPECT(d_default.reason == PauseReason::BatteryDC);

        cfg.allow_on_battery = true;
        PolicyDecision d_override = EvaluatePolicy(cfg, in);
        EXPECT(d_override.active == true);

        in.power.battery_percent = 20;
        PolicyDecision d_low = EvaluatePolicy(cfg, in);
        EXPECT(d_low.active == false);
        EXPECT(d_low.reason == PauseReason::BatteryLow);
        EXPECT(FormatStatusText(d_low, 8) == "Paused: Low Battery (20%)");
    }

    std::cout << "[PASS] TestStateMachinePriorities\n";
}

void TestWorkloadExecution() {
    uint64_t state = 0x123456789ABCDEF0ULL;
    uint64_t before = state;
    RunWorkloadBatch(state, WorkloadMode::Continuous);
    EXPECT(state != 0 && state != before);

    before = state;
    RunWorkloadBatch(state, WorkloadMode::Relax);
    EXPECT(state != 0 && state != before);

    before = state;
    RunWorkloadBatch(state, WorkloadMode::Pulsed);
    EXPECT(state != 0 && state != before);

    std::cout << "[PASS] TestWorkloadExecution\n";
}

} // namespace

int main() {
    TestDefaultConfigAndWhitelistHelpers();
    TestConfigJsonRoundtripAndPartialParse();
    TestStateMachinePriorities();
    TestWorkloadExecution();
    std::cout << "[PASS] All " << g_passed << " assertions succeeded.\n";
    return 0;
}
