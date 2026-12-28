#include "core/config.hpp"
#include "core/state_machine.hpp"
#include "platform/linux/daemon.hpp"
#include "platform/linux/power_monitor.hpp"
#include "platform/linux/process_monitor.hpp"
#include "platform/linux/worker_pool.hpp"

#include <csignal>
#include <cstdlib>
#include <ctime>
#include <unistd.h>

#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#ifndef KEEPALIVE_VERSION_STRING
#define KEEPALIVE_VERSION_STRING "0.3.0"
#endif

namespace {

volatile sig_atomic_t g_stop_requested = 0;
volatile sig_atomic_t g_toggle_pause_requested = 0;
volatile sig_atomic_t g_reload_config_requested = 0;

void HandleStopSignal(int) {
    g_stop_requested = 1;
}

void HandleTogglePauseSignal(int) {
    g_toggle_pause_requested = 1;
}

void HandleReloadSignal(int) {
    g_reload_config_requested = 1;
}

void InstallSignalHandlers() {
    struct sigaction sa_stop{};
    sa_stop.sa_handler = &HandleStopSignal;
    sigemptyset(&sa_stop.sa_mask);
    sa_stop.sa_flags = 0;
    sigaction(SIGINT, &sa_stop, nullptr);
    sigaction(SIGTERM, &sa_stop, nullptr);

    struct sigaction sa_usr1{};
    sa_usr1.sa_handler = &HandleTogglePauseSignal;
    sigemptyset(&sa_usr1.sa_mask);
    sa_usr1.sa_flags = 0;
    sigaction(SIGUSR1, &sa_usr1, nullptr);

    struct sigaction sa_hup{};
    sa_hup.sa_handler = &HandleReloadSignal;
    sigemptyset(&sa_hup.sa_mask);
    sa_hup.sa_flags = 0;
    sigaction(SIGHUP, &sa_hup, nullptr);
}

std::filesystem::path GetExecutablePath() {
    std::vector<char> buffer(4096, '\0');
    while (buffer.size() <= 65536) {
        const ssize_t len = readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
        if (len < 0) {
            return {};
        }
        if (static_cast<size_t>(len) < buffer.size() - 1) {
            buffer[static_cast<size_t>(len)] = '\0';
            return std::filesystem::path(buffer.data());
        }
        buffer.resize(buffer.size() * 2, '\0');
    }
    return {};
}

std::filesystem::path ResolveAbsolutePath(const std::filesystem::path& path) {
    if (path.empty()) {
        return {};
    }
    std::error_code ec;
    const std::filesystem::path abs = std::filesystem::absolute(path, ec);
    return ec ? path : abs.lexically_normal();
}

std::string FormatTimestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm tm_local{};
    localtime_r(&now, &tm_local);
    char buf[16];
    if (std::strftime(buf, sizeof(buf), "%H:%M:%S", &tm_local) == 0) {
        return "00:00:00";
    }
    return std::string(buf);
}

std::string FormatPowerSummary(const keepalive::core::PowerSnapshot& power) {
    if (power.on_ac_power) {
        if (power.battery_present) {
            return "AC (Battery " + std::to_string(power.battery_percent) + "%)";
        }
        return "AC";
    }
    if (power.battery_present) {
        return "Battery (" + std::to_string(power.battery_percent) + "%)";
    }
    return "Battery";
}

enum class ControlAction {
    None,
    Status,
    Stop,
    Reload,
    TogglePause
};

struct CliOptions {
    std::filesystem::path config_path;
    std::filesystem::path log_file;
    std::filesystem::path pid_file;
    std::optional<keepalive::core::WorkloadMode> mode_override;
    std::optional<uint32_t> pace_us_override;
    bool allow_battery_override = false;
    bool pause_on_start = false;
    bool daemonize = false;
    bool quiet = false;
    bool check_only = false;
    ControlAction control_action = ControlAction::None;
    bool show_help = false;
    bool show_version = false;
};

void PrintUsage(const char* argv0) {
    std::cout
        << "KeepAlive " << KEEPALIVE_VERSION_STRING << " (Linux)\n"
        << "Usage: " << argv0 << " [options]\n\n"
        << "Options:\n"
        << "  -c, --config <path>             Path to config.json (default: alongside binary)\n"
        << "      --mode <continuous|relax|pulsed>  Override workload mode (relax = low-power C0 PAUSE; pulsed = exp. C1 pacing)\n"
        << "      --pace-us <us>              Override Linux worker sleep pacing in microseconds (0 = pure C0 spin)\n"
        << "      --allow-battery             Allow keepalive on battery power for this session\n"
        << "      --pause-on-start            Start in manual paused state (0.0% CPU)\n"
        << "  -d, --daemon                    Detach and run in the background as a POSIX daemon\n"
        << "      --log-file <path>           Append status and error logs to a file (useful with --daemon)\n"
        << "      --pid-file <path>           Write PID to a custom file (also targeted by control flags)\n"
        << "      --check                     Print detected hardware/power/policy snapshot and exit\n"
        << "  -q, --quiet                     Suppress status transition logs\n"
        << "  -v, --version                   Print version and exit\n"
        << "  -h, --help                      Show this help message\n\n"
        << "Daemon Control:\n"
        << "      --status                    Check whether a KeepAlive instance is currently running\n"
        << "      --stop                      Stop the running KeepAlive instance (SIGTERM)\n"
        << "      --reload                    Reload config.json in the running instance (SIGHUP)\n"
        << "      --toggle-pause              Toggle manual pause / resume in the running instance (SIGUSR1)\n\n"
        << "Runtime Signals:\n"
        << "  SIGINT / SIGTERM                Stop workers cleanly and exit\n"
        << "  SIGUSR1                         Toggle manual pause / resume\n"
        << "  SIGHUP                          Reload config.json from disk\n";
}

bool SetControlAction(CliOptions& opts, ControlAction action, std::string& error_out) {
    if (opts.control_action != ControlAction::None) {
        error_out = "Only one of --status, --stop, --reload, or --toggle-pause may be specified.";
        return false;
    }
    opts.control_action = action;
    return true;
}

bool ParseCli(int argc, char** argv, CliOptions& opts, std::string& error_out) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "-h" || arg == "--help") {
            opts.show_help = true;
            return true;
        }
        if (arg == "-v" || arg == "--version") {
            opts.show_version = true;
            return true;
        }
        if (arg == "-q" || arg == "--quiet") {
            opts.quiet = true;
        } else if (arg == "-d" || arg == "--daemon") {
            opts.daemonize = true;
        } else if (arg == "--check") {
            opts.check_only = true;
        } else if (arg == "--status") {
            if (!SetControlAction(opts, ControlAction::Status, error_out)) {
                return false;
            }
        } else if (arg == "--stop") {
            if (!SetControlAction(opts, ControlAction::Stop, error_out)) {
                return false;
            }
        } else if (arg == "--reload") {
            if (!SetControlAction(opts, ControlAction::Reload, error_out)) {
                return false;
            }
        } else if (arg == "--toggle-pause") {
            if (!SetControlAction(opts, ControlAction::TogglePause, error_out)) {
                return false;
            }
        } else if (arg == "--allow-battery") {
            opts.allow_battery_override = true;
        } else if (arg == "--pause-on-start") {
            opts.pause_on_start = true;
        } else if (arg == "-c" || arg == "--config") {
            if (i + 1 >= argc) {
                error_out = "Missing path argument for " + std::string(arg);
                return false;
            }
            opts.config_path = argv[++i];
        } else if (arg == "--log-file") {
            if (i + 1 >= argc) {
                error_out = "Missing path argument for --log-file";
                return false;
            }
            opts.log_file = argv[++i];
        } else if (arg == "--pid-file") {
            if (i + 1 >= argc) {
                error_out = "Missing path argument for --pid-file";
                return false;
            }
            opts.pid_file = argv[++i];
        } else if (arg == "--mode") {
            if (i + 1 >= argc) {
                error_out = "Missing value for --mode (expected 'continuous', 'relax', or 'pulsed')";
                return false;
            }
            const std::string mode_val = keepalive::core::ToLowerAscii(argv[++i]);
            if (mode_val == "continuous") {
                opts.mode_override = keepalive::core::WorkloadMode::Continuous;
            } else if (mode_val == "relax") {
                opts.mode_override = keepalive::core::WorkloadMode::Relax;
            } else if (mode_val == "pulsed") {
                opts.mode_override = keepalive::core::WorkloadMode::Pulsed;
            } else {
                error_out = "Invalid --mode value: " + mode_val + " (expected 'continuous', 'relax', or 'pulsed')";
                return false;
            }
        } else if (arg == "--pace-us") {
            if (i + 1 >= argc) {
                error_out = "Missing integer value for --pace-us";
                return false;
            }
            try {
                const long val = std::stol(argv[++i]);
                if (val < 0 || val > 5000) {
                    error_out = "--pace-us must be between 0 and 5000";
                    return false;
                }
                opts.pace_us_override = static_cast<uint32_t>(val);
            } catch (...) {
                error_out = "Invalid integer value for --pace-us";
                return false;
            }
        } else {
            error_out = "Unknown argument: " + std::string(arg);
            return false;
        }
    }

    if (opts.control_action != ControlAction::None && (opts.daemonize || opts.check_only)) {
        error_out = "Control flags (--status/--stop/--reload/--toggle-pause) cannot be combined with --daemon or --check.";
        return false;
    }
    if (opts.daemonize && opts.check_only) {
        error_out = "--daemon cannot be combined with --check.";
        return false;
    }
    return true;
}

void ApplyCliOverrides(keepalive::core::Config& cfg, const CliOptions& opts) {
    if (opts.mode_override.has_value()) {
        cfg.workload_mode = *opts.mode_override;
    }
    if (opts.allow_battery_override) {
        cfg.allow_on_battery = true;
    }
}

uint32_t ResolveEffectivePaceUs(
    const keepalive::core::Config& cfg,
    const CliOptions& opts,
    uint32_t recommended_c1_pace_us) {
    if (opts.pace_us_override.has_value()) {
        return *opts.pace_us_override;
    }
    if (cfg.workload_mode == keepalive::core::WorkloadMode::Pulsed) {
        return recommended_c1_pace_us;
    }
    return 0;
}

void SleepInterruptibleMs(int milliseconds) {
    if (milliseconds <= 0) {
        return;
    }
    struct timespec req{};
    req.tv_sec = milliseconds / 1000;
    req.tv_nsec = static_cast<long>(milliseconds % 1000) * 1000000L;
    (void)nanosleep(&req, nullptr);
}

int RunControlAction(const CliOptions& opts) {
    using namespace keepalive::platform::linux_backend;

    const std::filesystem::path pid_file = ResolveAbsolutePath(opts.pid_file);

    switch (opts.control_action) {
        case ControlAction::Status: {
            const RunningInstanceInfo info = QueryRunningInstance(pid_file);
            if (info.running) {
                if (!opts.quiet) {
                    std::cout << "KeepAlive is running (PID " << info.pid << ")\n";
                }
                return 0;
            }
            if (!opts.quiet) {
                std::cout << "KeepAlive is not running.\n";
            }
            return 1;
        }
        case ControlAction::Stop: {
            pid_t pid = -1;
            std::string err;
            if (!StopRunningInstance(pid_file, 3000, pid, err)) {
                std::cerr << "Error: " << err << "\n";
                return 1;
            }
            if (!opts.quiet) {
                std::cout << "KeepAlive (PID " << pid << ") stopped.\n";
            }
            return 0;
        }
        case ControlAction::Reload: {
            pid_t pid = -1;
            std::string err;
            if (!SendSignalToRunningInstance(SIGHUP, pid_file, pid, err)) {
                std::cerr << "Error: " << err << "\n";
                return 1;
            }
            if (!opts.quiet) {
                std::cout << "Sent SIGHUP (config reload) to KeepAlive (PID " << pid << ").\n";
            }
            return 0;
        }
        case ControlAction::TogglePause: {
            pid_t pid = -1;
            std::string err;
            if (!SendSignalToRunningInstance(SIGUSR1, pid_file, pid, err)) {
                std::cerr << "Error: " << err << "\n";
                return 1;
            }
            if (!opts.quiet) {
                std::cout << "Sent SIGUSR1 (toggle pause) to KeepAlive (PID " << pid << ").\n";
            }
            return 0;
        }
        case ControlAction::None:
            break;
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    using namespace keepalive;
    using namespace keepalive::platform::linux_backend;

    CliOptions opts;
    std::string cli_err;
    if (!ParseCli(argc, argv, opts, cli_err)) {
        std::cerr << "Error: " << cli_err << "\n";
        PrintUsage(argv[0]);
        return 2;
    }

    if (opts.show_help) {
        PrintUsage(argv[0]);
        return 0;
    }
    if (opts.show_version) {
        std::cout << "KeepAlive " << KEEPALIVE_VERSION_STRING << " (Linux)\n";
        return 0;
    }
    if (opts.control_action != ControlAction::None) {
        return RunControlAction(opts);
    }

    const std::filesystem::path exe_path = GetExecutablePath();
    const std::filesystem::path exe_dir = exe_path.empty()
        ? std::filesystem::current_path()
        : exe_path.parent_path();
    const std::filesystem::path config_path = ResolveAbsolutePath(
        opts.config_path.empty() ? (exe_dir / "config.json") : opts.config_path);
    const std::filesystem::path log_file = ResolveAbsolutePath(opts.log_file);
    const std::filesystem::path pid_file = ResolveAbsolutePath(opts.pid_file);

    core::Config cfg;
    bool created_new = false;
    std::string config_err;
    if (!core::LoadOrCreateConfig(config_path, cfg, &created_new, &config_err)) {
        std::cerr << "[WARN] " << (config_err.empty() ? "Failed to load config.json; using defaults." : config_err) << "\n";
    }
    ApplyCliOverrides(cfg, opts);

    LinuxPowerMonitor power_monitor;
    LinuxProcessMonitor process_monitor;
    const uint32_t recommended_c1_pace_us = LinuxWorkerPool::DetectRecommendedC1PaceUs();
    const uint32_t effective_pace_us = ResolveEffectivePaceUs(cfg, opts, recommended_c1_pace_us);

    if (opts.check_only) {
        const long online = sysconf(_SC_NPROCESSORS_ONLN);
        const uint32_t cores = online > 0 ? static_cast<uint32_t>(online) : 1;
        core::PolicyInput input{};
        input.manual_pause = opts.pause_on_start;
        input.matched_game_exe = process_monitor.FindRunningWhitelistedProcess(cfg.game_whitelist);
        input.fullscreen_d3d_active = process_monitor.IsFullscreenD3DActive();
        input.power = power_monitor.QueryPower();
        const core::PolicyDecision decision = core::EvaluatePolicy(cfg, input);

        std::cout
            << "KeepAlive " << KEEPALIVE_VERSION_STRING << " (Linux --check)\n"
            << "Config     : " << config_path.string() << (created_new ? " (created)" : "") << "\n"
            << "Cores      : " << cores << "\n"
            << "Mode       : " << core::WorkloadModeToString(cfg.workload_mode)
            << " (pace=" << effective_pace_us << "us, C1-rec=" << recommended_c1_pace_us << "us)\n"
            << "Poll (ms)  : " << cfg.poll_interval_ms << "\n"
            << "Power      : " << FormatPowerSummary(input.power) << "\n"
            << "Game Match : " << (input.matched_game_exe.empty() ? "none" : input.matched_game_exe) << "\n"
            << "Decision   : " << core::FormatStatusText(decision, cores) << "\n";
        return 0;
    }

    DaemonStartupChannel startup_channel;
    if (opts.daemonize) {
        pid_t daemon_pid = -1;
        std::string daemon_err;
        const DaemonizeOutcome outcome = DaemonizeProcess(log_file, startup_channel, daemon_pid, daemon_err);
        if (outcome == DaemonizeOutcome::ParentSuccess) {
            if (!opts.quiet) {
                std::cout << "KeepAlive " << KEEPALIVE_VERSION_STRING
                          << " daemon started (PID " << daemon_pid << ")";
                if (!log_file.empty()) {
                    std::cout << " | log=" << log_file.string();
                }
                std::cout << "\n";
            }
            return 0;
        }
        if (outcome == DaemonizeOutcome::ParentFailed) {
            std::cerr << "Error: " << daemon_err << "\n";
            return 1;
        }
    } else if (!log_file.empty()) {
        std::string log_err;
        if (!RedirectOutputToFile(log_file, log_err)) {
            std::cerr << "Error: " << log_err << "\n";
            return 1;
        }
    }

    SingleInstanceLock instance_lock;
    std::string lock_err;
    if (!instance_lock.Acquire(lock_err)) {
        if (opts.daemonize) {
            startup_channel.NotifyError(lock_err);
        } else {
            std::cerr << "Error: " << lock_err << "\n";
        }
        return 1;
    }

    PidFileGuard pid_guard;
    if (!pid_file.empty()) {
        std::string pid_err;
        if (!pid_guard.Write(pid_file, pid_err)) {
            if (opts.daemonize) {
                startup_channel.NotifyError(pid_err);
            } else {
                std::cerr << "Error: " << pid_err << "\n";
            }
            return 1;
        }
    }

    InstallSignalHandlers();

    LinuxWorkerPool worker_pool;
    if (!worker_pool.Start()) {
        const std::string err = "Failed to initialize KeepAlive worker threads.";
        if (opts.daemonize) {
            startup_channel.NotifyError(err);
        } else {
            std::cerr << "Error: " << err << "\n";
        }
        return 1;
    }
    worker_pool.SetWorkloadMode(cfg.workload_mode);
    worker_pool.SetPaceIntervalUs(effective_pace_us);

    if (opts.daemonize) {
        startup_channel.NotifyReady();
    }

    bool manual_pause = opts.pause_on_start;
    bool has_previous_decision = false;
    core::PolicyDecision last_decision{};

    if (!opts.quiet) {
        std::cout
            << "[" << FormatTimestamp() << "] KeepAlive " << KEEPALIVE_VERSION_STRING
            << (opts.daemonize ? " (Linux daemon)" : " (Linux)") << " started | PID " << getpid()
            << " | " << worker_pool.CoreCount() << " cores"
            << " | mode=" << core::WorkloadModeToString(cfg.workload_mode)
            << " | pace=" << worker_pool.PaceIntervalUs() << "us"
            << " | poll=" << cfg.poll_interval_ms << "ms"
            << " | config=" << config_path.string() << "\n"
            << std::flush;
    }

    while (!g_stop_requested) {
        if (g_reload_config_requested) {
            g_reload_config_requested = 0;
            core::Config reloaded;
            std::string reload_err;
            if (core::LoadOrCreateConfig(config_path, reloaded, nullptr, &reload_err)) {
                ApplyCliOverrides(reloaded, opts);
                cfg = std::move(reloaded);
                worker_pool.SetWorkloadMode(cfg.workload_mode);
                worker_pool.SetPaceIntervalUs(ResolveEffectivePaceUs(cfg, opts, recommended_c1_pace_us));
                if (!opts.quiet) {
                    std::cout << "[" << FormatTimestamp() << "] Reloaded config ("
                              << core::WorkloadModeToString(cfg.workload_mode)
                              << ", pace=" << worker_pool.PaceIntervalUs() << "us, poll="
                              << cfg.poll_interval_ms << "ms)\n" << std::flush;
                }
            } else {
                std::cerr << "[" << FormatTimestamp() << "] [WARN] Config reload failed: "
                          << reload_err << "\n" << std::flush;
            }
        }

        if (g_toggle_pause_requested) {
            g_toggle_pause_requested = 0;
            manual_pause = !manual_pause;
        }

        core::PolicyInput input{};
        input.manual_pause = manual_pause;
        input.matched_game_exe = process_monitor.FindRunningWhitelistedProcess(cfg.game_whitelist);
        input.fullscreen_d3d_active = process_monitor.IsFullscreenD3DActive();
        input.power = power_monitor.QueryPower();

        const core::PolicyDecision decision = core::EvaluatePolicy(cfg, input);
        if (!has_previous_decision || decision != last_decision) {
            worker_pool.SetActive(decision.active);
            last_decision = decision;
            has_previous_decision = true;

            if (!opts.quiet) {
                std::cout << "[" << FormatTimestamp() << "] "
                          << core::FormatStatusText(decision, worker_pool.CoreCount())
                          << " | Power: " << FormatPowerSummary(input.power) << "\n"
                          << std::flush;
            }
        }

        if (!g_stop_requested && !g_toggle_pause_requested && !g_reload_config_requested) {
            SleepInterruptibleMs(cfg.poll_interval_ms);
        }
    }

    worker_pool.Stop();
    if (!opts.quiet) {
        std::cout << "[" << FormatTimestamp() << "] KeepAlive stopped cleanly.\n" << std::flush;
    }
    return 0;
}
