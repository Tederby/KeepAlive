#include "platform/linux/process_monitor.hpp"

#include "core/config.hpp"

#include <dirent.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string>
#include <string_view>
#include <unordered_map>

namespace keepalive::platform::linux_backend {

namespace {

bool IsNumericPid(const char* name) noexcept {
    if (name == nullptr || name[0] == '\0') {
        return false;
    }
    for (const char* p = name; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') {
            return false;
        }
    }
    return true;
}

std::string ExtractBasename(std::string_view raw) {
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back()))) {
        raw.remove_suffix(1);
    }
    const size_t pos = raw.find_last_of("/\\");
    if (pos != std::string_view::npos) {
        return std::string(raw.substr(pos + 1));
    }
    return std::string(raw);
}

bool ReadCommFile(const std::string& pid_str, std::string& out) {
    std::ifstream file("/proc/" + pid_str + "/comm");
    if (!file.is_open()) {
        return false;
    }
    if (!std::getline(file, out)) {
        return false;
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) {
        out.pop_back();
    }
    return !out.empty();
}

std::vector<std::string> ReadCmdlineArgs(const std::string& pid_str) {
    std::vector<std::string> args;
    std::ifstream file("/proc/" + pid_str + "/cmdline", std::ios::binary);
    if (!file.is_open()) {
        return args;
    }

    char buf[4096];
    file.read(buf, sizeof(buf));
    const std::streamsize count = file.gcount();
    if (count <= 0) {
        return args;
    }

    std::string_view raw(buf, static_cast<size_t>(count));
    size_t start = 0;
    while (start < raw.size()) {
        const size_t nul = raw.find('\0', start);
        const size_t end = (nul == std::string_view::npos) ? raw.size() : nul;
        if (end > start) {
            args.emplace_back(raw.substr(start, end - start));
            if (args.size() >= 8) {
                break;
            }
        }
        if (nul == std::string_view::npos) {
            break;
        }
        start = nul + 1;
    }
    return args;
}

bool IsLauncherWrapper(const std::string& lower_name) {
    return lower_name == "wine" ||
           lower_name == "wine64" ||
           lower_name == "wine-preloader" ||
           lower_name == "wine64-preloader" ||
           lower_name == "proton" ||
           lower_name == "reaper" ||
           lower_name == "gamemoderun" ||
           lower_name == "env";
}

} // namespace

void LinuxProcessMonitor::EnsureWhitelistCache(const std::vector<std::string>& whitelist) const {
    if (cached_source_ == whitelist) {
        return;
    }
    cached_source_ = whitelist;
    cached_lower_entries_.clear();
    cached_lower_entries_.reserve(whitelist.size());
    for (const auto& entry : whitelist) {
        if (entry.empty()) {
            continue;
        }
        std::string lower = core::ToLowerAscii(entry);
        if (!lower.empty()) {
            cached_lower_entries_.emplace_back(std::move(lower), entry);
        }
    }
}

std::string LinuxProcessMonitor::FindRunningWhitelistedProcess(
    const std::vector<std::string>& whitelist) const {
    if (whitelist.empty()) {
        return {};
    }

    EnsureWhitelistCache(whitelist);
    if (cached_lower_entries_.empty()) {
        return {};
    }

    DIR* proc_dir = opendir("/proc");
    if (proc_dir == nullptr) {
        return {};
    }

    const std::string self_pid = std::to_string(getpid());
    std::string matched;

    while (const dirent* ent = readdir(proc_dir)) {
        if (!IsNumericPid(ent->d_name)) {
            continue;
        }
        const std::string pid_str(ent->d_name);
        if (pid_str == self_pid) {
            continue;
        }

        std::string comm;
        if (ReadCommFile(pid_str, comm)) {
            const std::string lower_comm = core::ToLowerAscii(comm);
            for (const auto& [target_lower, display_name] : cached_lower_entries_) {
                if (lower_comm == target_lower) {
                    matched = display_name;
                    break;
                }
            }
            if (!matched.empty()) {
                break;
            }
        }

        const auto args = ReadCmdlineArgs(pid_str);
        if (args.empty()) {
            continue;
        }

        const std::string argv0_base = core::ToLowerAscii(ExtractBasename(args[0]));
        for (const auto& [target_lower, display_name] : cached_lower_entries_) {
            if (argv0_base == target_lower) {
                matched = display_name;
                break;
            }
        }
        if (!matched.empty()) {
            break;
        }

        // Inspect subsequent arguments when launched through Wine/Proton/game wrappers.
        if (IsLauncherWrapper(argv0_base)) {
            for (size_t i = 1; i < args.size() && matched.empty(); ++i) {
                const std::string arg_base = core::ToLowerAscii(ExtractBasename(args[i]));
                for (const auto& [target_lower, display_name] : cached_lower_entries_) {
                    if (arg_base == target_lower) {
                        matched = display_name;
                        break;
                    }
                }
            }
            if (!matched.empty()) {
                break;
            }
        }
    }

    closedir(proc_dir);
    return matched;
}

std::vector<RunningProcessInfo> LinuxProcessMonitor::ListRunningProcessesDetailed() const {
    std::vector<RunningProcessInfo> results;

    DIR* proc_dir = opendir("/proc");
    if (proc_dir == nullptr) {
        return results;
    }

    const std::string self_pid = std::to_string(getpid());
    std::unordered_map<std::string, RunningProcessInfo> seen;

    while (const dirent* ent = readdir(proc_dir)) {
        if (!IsNumericPid(ent->d_name)) {
            continue;
        }
        const std::string pid_str(ent->d_name);
        if (pid_str == self_pid) {
            continue;
        }

        const auto args = ReadCmdlineArgs(pid_str);
        if (args.empty()) {
            // Skip kernel threads that have an empty cmdline.
            continue;
        }

        std::string name = ExtractBasename(args[0]);
        if (name.empty()) {
            ReadCommFile(pid_str, name);
        }
        if (name.empty()) {
            continue;
        }

        const std::string lower = core::ToLowerAscii(name);
        if (lower == "keepalive") {
            continue;
        }
        if (seen.find(lower) == seen.end()) {
            seen.emplace(lower, RunningProcessInfo{std::move(name), false});
        }
    }

    closedir(proc_dir);

    results.reserve(seen.size());
    for (auto& kv : seen) {
        results.push_back(std::move(kv.second));
    }
    std::sort(results.begin(), results.end(), [](const RunningProcessInfo& a, const RunningProcessInfo& b) {
        return core::ToLowerAscii(a.exe_name) < core::ToLowerAscii(b.exe_name);
    });
    return results;
}

std::vector<std::string> LinuxProcessMonitor::ListRunningProcesses() const {
    auto detailed = ListRunningProcessesDetailed();
    std::vector<std::string> results;
    results.reserve(detailed.size());
    for (auto& item : detailed) {
        results.push_back(std::move(item.exe_name));
    }
    return results;
}

bool LinuxProcessMonitor::IsFullscreenD3DActive() const {
    // Wayland desktop environments do not expose a universal user-mode fullscreen query.
    return false;
}

} // namespace keepalive::platform::linux_backend
