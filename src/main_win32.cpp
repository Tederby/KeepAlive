#include "core/config.hpp"
#include "platform/win32/main_window.hpp"
#include "platform/win32/power_monitor.hpp"
#include "platform/win32/process_monitor.hpp"
#include "platform/win32/win32_raii.hpp"
#include "platform/win32/worker_pool.hpp"

#include <windows.h>
#include <commctrl.h>
#include <objbase.h>

#include <filesystem>
#include <string>
#include <vector>

namespace {

std::filesystem::path GetExecutablePath() {
    std::vector<wchar_t> buffer(MAX_PATH, L'\0');
    while (buffer.size() <= 32768) {
        const DWORD len = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (len == 0) {
            return {};
        }
        if (len < buffer.size()) {
            return std::filesystem::path(buffer.data(), buffer.data() + len);
        }
        buffer.resize(buffer.size() * 2, L'\0');
    }
    return {};
}

struct ScopedComInit {
    bool initialized = false;
    ScopedComInit() {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        initialized = SUCCEEDED(hr);
    }
    ~ScopedComInit() {
        if (initialized) {
            CoUninitialize();
        }
    }
};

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

    ScopedComInit com_guard;

    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    const std::filesystem::path exe_path = GetExecutablePath();
    const std::filesystem::path exe_dir = exe_path.empty()
        ? std::filesystem::current_path()
        : exe_path.parent_path();
    const std::filesystem::path config_path = exe_dir / "config.json";

    core::Config cfg;
    std::string config_err;
    if (!core::LoadOrCreateConfig(config_path, cfg, nullptr, &config_err) && config_err.empty()) {
        config_err = "Failed to load config.json.";
    }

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
        exe_path,
        config_path,
        std::move(cfg),
        std::move(config_err),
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
