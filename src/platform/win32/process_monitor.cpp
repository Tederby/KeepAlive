#include "platform/win32/process_monitor.hpp"

#include "core/config.hpp"
#include "platform/win32/win32_raii.hpp"

#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <set>
#include <unordered_map>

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

} // namespace

std::string Win32ProcessMonitor::FindRunningWhitelistedProcess(
    const std::vector<std::string>& whitelist) const {
    if (whitelist.empty()) {
        return {};
    }

    std::unordered_map<std::string, std::string> lookup;
    lookup.reserve(whitelist.size());
    for (const auto& entry : whitelist) {
        if (!entry.empty()) {
            lookup.emplace(core::ToLowerAscii(entry), entry);
        }
    }
    if (lookup.empty()) {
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
        const std::string exe_utf8 = WideToUtf8(pe.szExeFile);
        const std::string lower = core::ToLowerAscii(exe_utf8);
        auto it = lookup.find(lower);
        if (it != lookup.end()) {
            return it->second;
        }
    } while (Process32NextW(snap.Get(), &pe));

    return {};
}

std::vector<std::string> Win32ProcessMonitor::ListRunningProcesses() const {
    std::vector<std::string> results;
    UniqueHandle snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snap.IsValid()) {
        return results;
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (!Process32FirstW(snap.Get(), &pe)) {
        return results;
    }

    std::unordered_map<std::string, std::string> seen;
    do {
        const std::string exe_utf8 = WideToUtf8(pe.szExeFile);
        if (exe_utf8.empty()) {
            continue;
        }
        const std::string lower = core::ToLowerAscii(exe_utf8);
        if (IsSystemNoiseProcess(lower)) {
            continue;
        }
        seen.emplace(lower, exe_utf8);
    } while (Process32NextW(snap.Get(), &pe));

    results.reserve(seen.size());
    for (auto& kv : seen) {
        results.push_back(std::move(kv.second));
    }
    std::sort(results.begin(), results.end(), [](const std::string& a, const std::string& b) {
        return core::ToLowerAscii(a) < core::ToLowerAscii(b);
    });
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
