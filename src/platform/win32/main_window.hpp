#pragma once

#include "core/config.hpp"
#include "core/state_machine.hpp"
#include "platform/platform_interfaces.hpp"
#include "platform/win32/tray_icon.hpp"
#include "platform/win32/win32_raii.hpp"

#include <windows.h>

#include <filesystem>
#include <string>

namespace keepalive::platform::win32 {

class MainWindow {
public:
    MainWindow(
        HINSTANCE instance,
        UINT show_existing_msg,
        std::filesystem::path config_path,
        core::Config initial_config,
        IWorkerPool& worker_pool,
        IPowerMonitor& power_monitor,
        IProcessMonitor& process_monitor);

    ~MainWindow();

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    bool Create(bool start_minimized);
    int RunMessageLoop();

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam);

    void CreateChildControls();
    void ApplySystemTitleBarTheme();
    void PopulateControlsFromConfig();
    void RefreshWhitelistBox();
    void EvaluateAndApplyPolicy();
    void RestartPollTimer();
    void PersistConfig();
    void ReloadConfigFromDisk();
    void OpenConfigInEditor();
    void ShowAndFocusWindow();
    void HideToTray();

    void OnPickRunningApp();
    void OnBrowseExecutable();
    void OnRemoveSelectedWhitelist();
    void OnBatteryThresholdChanged();

    int Scale(int logical_px) const;

    HINSTANCE instance_ = nullptr;
    UINT show_existing_msg_ = 0;
    std::filesystem::path config_path_;
    core::Config config_;
    IWorkerPool& worker_pool_;
    IPowerMonitor& power_monitor_;
    IProcessMonitor& process_monitor_;

    Win32TrayIcon tray_;
    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    bool exiting_ = false;
    bool manual_pause_ = false;
    bool updating_ui_ = false;

    core::PolicyDecision current_decision_{};
    core::PowerSnapshot last_power_{};

    UniqueFont font_regular_;
    UniqueFont font_bold_;
    UniqueFont font_small_;

    // Child control handles
    HWND lbl_status_ = nullptr;
    HWND lbl_substatus_ = nullptr;
    HWND btn_toggle_pause_ = nullptr;
    HWND btn_hide_tray_ = nullptr;

    HWND chk_fullscreen_ = nullptr;
    HWND chk_battery_ = nullptr;
    HWND edit_battery_pct_ = nullptr;
    HWND chk_start_min_ = nullptr;
    HWND combo_mode_ = nullptr;

    HWND list_whitelist_ = nullptr;
    HWND btn_pick_running_ = nullptr;
    HWND btn_browse_exe_ = nullptr;
    HWND btn_remove_exe_ = nullptr;

    HWND btn_open_config_ = nullptr;
    HWND btn_reload_config_ = nullptr;
    HWND btn_exit_ = nullptr;
};

} // namespace keepalive::platform::win32
