#include "core/config.hpp"
#include "platform/win32/main_window.hpp"
#include "platform/win32/power_monitor.hpp"
#include "platform/win32/process_monitor.hpp"
#include "platform/win32/win32_raii.hpp"
#include "platform/win32/worker_pool.hpp"

#include <windows.h>
#include <commctrl.h>

#include <filesystem>

namespace {

std::filesystem::path GetExecutableDirectory() {
    wchar_t buffer[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return std::filesystem::current_path();
    }
    return std::filesystem::path(buffer).parent_path();
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    using namespace keepalive;

    const UINT show_existing_msg = RegisterWindowMessageW(L"KeepAlive_ShowExistingInstance_v1");

    // Single-instance guard: focus existing window if already running.
    platform::win32::UniqueHandle single_instance_mutex(
        CreateMutexW(nullptr, FALSE, L"Local\\KeepAlive_Zen2_CC6_Guard_SingleInstance"));
    if (single_instance_mutex.IsValid() && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (show_existing_msg != 0) {
            PostMessageW(HWND_BROADCAST, show_existing_msg, 0, 0);
        }
        return 0;
    }

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    const std::filesystem::path config_path = GetExecutableDirectory() / "config.json";
    core::Config cfg;
    core::LoadOrCreateConfig(config_path, cfg, nullptr, nullptr);

    platform::win32::Win32WorkerPool worker_pool;
    if (!worker_pool.Start()) {
        MessageBoxW(nullptr, L"Failed to initialize KeepAlive worker threads.", L"KeepAlive", MB_OK | MB_ICONERROR);
        return 1;
    }

    platform::win32::Win32PowerMonitor power_monitor;
    platform::win32::Win32ProcessMonitor process_monitor;

    const bool start_minimized = cfg.start_minimized;

    platform::win32::MainWindow main_window(
        instance,
        show_existing_msg,
        config_path,
        std::move(cfg),
        worker_pool,
        power_monitor,
        process_monitor);

    if (!main_window.Create(start_minimized)) {
        worker_pool.Stop();
        MessageBoxW(nullptr, L"Failed to create KeepAlive main window.", L"KeepAlive", MB_OK | MB_ICONERROR);
        return 1;
    }

    const int exit_code = main_window.RunMessageLoop();
    worker_pool.Stop();
    return exit_code;
}
