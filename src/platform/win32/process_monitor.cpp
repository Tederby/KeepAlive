#include "platform/win32/process_monitor.hpp"

#include "core/config.hpp"
#include "platform/win32/win32_raii.hpp"

#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace keepalive::platform::win32 {

namespace {

bool IsSystemNoiseProcess(const std::string& lower_name) {
    static const std::set<std::string> kNoise = {
        "[system process]",
        "system",
        "registry",
        "smss.exe",
        "csrss.exe",
        "wininit.exe",
        "services.exe",
        "lsass.exe",
        "svchost.exe",
        "fontdrvhost.exe",
        "dwm.exe",
        "memory compression",
        "spoolsv.exe",
        "conhost.exe",
        "runtimebroker.exe",
        "dllhost.exe",
        "taskhostw.exe",
        "sihost.exe",
        "ctfmon.exe",
        "searchindexer.exe",
        "keepalive.exe"
    };
    return kNoise.find(lower_name) != kNoise.end();
}

wchar_t ToLowerAsciiChar(wchar_t c) noexcept {
    if (c >= L'A' && c <= L'Z') {
        return static_cast<wchar_t>(c - L'A' + L'a');
    }
    return c;
}

bool EqualsLowerWideAscii(const wchar_t* raw_exe, const std::wstring& lower_target) noexcept {
    size_t i = 0;
    const size_t n = lower_target.size();
    while (i < n && raw_exe[i] != L'\0') {
        if (ToLowerAsciiChar(raw_exe[i]) != lower_target[i]) {
            return false;
        }
        ++i;
    }
    return (i == n && raw_exe[i] == L'\0');
}

BOOL CALLBACK CollectVisibleWindowPids(HWND hwnd, LPARAM lparam) {
    if (!IsWindowVisible(hwnd)) {
        return TRUE;
    }
    if (GetWindowTextLengthW(hwnd) == 0) {
        return TRUE;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != 0) {
        auto* pids = reinterpret_cast<std::unordered_set<DWORD>*>(lparam);
        pids->insert(pid);
    }
    return TRUE;
}

} // namespace

void Win32ProcessMonitor::EnsureWhitelistCache(const std::vector<std::string>& whitelist) const {
    if (cached_source_ == whitelist) {
        return;
    }
    cached_source_ = whitelist;
    cached_wide_entries_.clear();
    cached_wide_entries_.reserve(whitelist.size());
    for (const auto& entry : whitelist) {
        if (entry.empty()) {
            continue;
        }
        std::wstring wide_lower = Utf8ToWide(core::ToLowerAscii(entry));
        if (!wide_lower.empty()) {
            cached_wide_entries_.emplace_back(std::move(wide_lower), entry);
        }
    }
}

std::string Win32ProcessMonitor::FindRunningWhitelistedProcess(
    const std::vector<std::string>& whitelist) const {
    if (whitelist.empty()) {
        return {};
    }

    EnsureWhitelistCache(whitelist);
    if (cached_wide_entries_.empty()) {
        return {};
    }

    UniqueHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap.IsValid()) {
        return {};
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (!Process32FirstW(snap.Get(), &pe)) {
        return {};
    }

    do {
        for (const auto& [wide_lower, display_name] : cached_wide_entries_) {
            if (EqualsLowerWideAscii(pe.szExeFile, wide_lower)) {
                return display_name;
            }
        }
    } while (Process32NextW(snap.Get(), &pe));

    return {};
}

std::vector<RunningProcessInfo> Win32ProcessMonitor::ListRunningProcessesDetailed() const {
    std::vector<RunningProcessInfo> results;

    std::unordered_set<DWORD> windowed_pids;
    EnumWindows(&CollectVisibleWindowPids, reinterpret_cast<LPARAM>(&windowed_pids));

    UniqueHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap.IsValid()) {
        return results;
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (!Process32FirstW(snap.Get(), &pe)) {
        return results;
    }

    std::unordered_map<std::string, RunningProcessInfo> seen;
    do {
        const std::string exe_utf8 = WideToUtf8(pe.szExeFile);
        if (exe_utf8.empty()) {
            continue;
        }
        const std::string lower = core::ToLowerAscii(exe_utf8);
        if (IsSystemNoiseProcess(lower)) {
            continue;
        }
        const bool has_win = (windowed_pids.find(pe.th32ProcessID) != windowed_pids.end());
        auto it = seen.find(lower);
        if (it == seen.end()) {
            seen.emplace(lower, RunningProcessInfo{exe_utf8, has_win});
        } else if (has_win) {
            it->second.has_visible_window = true;
        }
    } while (Process32NextW(snap.Get(), &pe));

    results.reserve(seen.size());
    for (auto& kv : seen) {
        results.push_back(std::move(kv.second));
    }
    std::sort(results.begin(), results.end(), [](const RunningProcessInfo& a, const RunningProcessInfo& b) {
        if (a.has_visible_window != b.has_visible_window) {
            return a.has_visible_window > b.has_visible_window;
        }
        return core::ToLowerAscii(a.exe_name) < core::ToLowerAscii(b.exe_name);
    });
    return results;
}

std::vector<std::string> Win32ProcessMonitor::ListRunningProcesses() const {
    auto detailed = ListRunningProcessesDetailed();
    std::vector<std::string> results;
    results.reserve(detailed.size());
    for (auto& item : detailed) {
        results.push_back(std::move(item.exe_name));
    }
    return results;
}

bool Win32ProcessMonitor::IsFullscreenD3DActive() const {
    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED(SHQueryUserNotificationState(&state))) {
        return state == QUNS_RUNNING_D3D_FULL_SCREEN;
    }
    return false;
}

} // namespace keepalive::platform::win32
