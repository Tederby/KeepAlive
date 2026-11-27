#pragma once

#include "core/config.hpp"
#include "core/state_machine.hpp"
#include "platform/platform_interfaces.hpp"
#include "platform/win32/system_info.hpp"
#include "platform/win32/tray_icon.hpp"
#include "platform/win32/ui_theme.hpp"
#include "platform/win32/win32_raii.hpp"

#include <windows.h>

#include <chrono>
#include <filesystem>
#include <string>

namespace keepalive::platform::win32 {

class MainWindow {
public:
    MainWindow(
        HINSTANCE instance,
        UINT show_existing_msg,
        std::filesystem::path exe_path,
        std::filesystem::path config_path,
        core::Config initial_config,
        std::string startup_config_error,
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
    static LRESULT CALLBACK HoverButtonSubclassProc(
        HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR subclass_id, DWORD_PTR ref_data);

    LRESULT HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam);

    void RefreshThemeResources();
    void ApplyWindowChromeTheme();
    void RecreateFonts();
    void CreateChildControls();
    void LayoutControls();
    void AttachHoverSubclass(HWND ctrl);

    void PaintWindow(HDC hdc);
    void DrawOwnerButton(const DRAWITEMSTRUCT* dis);
    void DrawOwnerRockerSwitch(const DRAWITEMSTRUCT* dis, const wchar_t* label, bool checked, bool enabled);
    void DrawOwnerWhitelistItem(const DRAWITEMSTRUCT* dis);

    void PopulateControlsFromConfig();
    void RefreshWhitelistBox();
    void EvaluateAndApplyPolicy();
    void RestartPollTimer();
    void SyncGlobalHotkey();
    void PersistConfig();
    void ReloadConfigFromDisk();
    void OpenConfigInEditor();
    void ShowAndFocusWindow();
    void HideToTray();

    void StartTimedPauseMinutes(int minutes);
    void CancelTimedPause();
    int RemainingTimedPauseSeconds() const;
    void ShowTimedPauseButtonMenu();

    void OnPickRunningApp();
    void OnBrowseExecutable();
    void OnRemoveSelectedWhitelist();
    void OnBatteryThresholdChanged(bool commit_format);
    void OnToggleStartupShortcut();

    int Scale(int logical_px) const;

    HINSTANCE instance_ = nullptr;
    UINT show_existing_msg_ = 0;
    UINT taskbar_created_msg_ = 0;
    std::filesystem::path exe_path_;
    std::filesystem::path config_path_;
    core::Config config_;
    std::string startup_config_error_;
    bool config_load_failed_on_boot_ = false;

    IWorkerPool& worker_pool_;
    IPowerMonitor& power_monitor_;
    IProcessMonitor& process_monitor_;

    Win32TrayIcon tray_;
    HWND hwnd_ = nullptr;
    HWND hovered_ctrl_ = nullptr;
    UINT dpi_ = 96;
    bool exiting_ = false;
    bool system_suspended_ = false;
    bool manual_pause_ = false;
    bool timed_pause_active_ = false;
    std::chrono::steady_clock::time_point timed_pause_until_{};
    bool startup_enabled_ = false;
    bool hotkey_registered_ = false;
    bool updating_ui_ = false;

    core::PolicyDecision current_decision_{};
    core::PowerSnapshot last_power_{};
    HostSystemInfo host_info_{};
    std::string last_telemetry_sig_;

    UiPalette palette_{};
    UniqueBrush brush_chassis_;
    UniqueBrush brush_module_;
    UniqueBrush brush_well_;

    UniqueFont font_mono_xs_;
    UniqueFont font_mono_sm_;
    UniqueFont font_mono_md_;
    UniqueFont font_sans_sm_;
    UniqueFont font_sans_bold_;

    // Child control handles
    HWND btn_toggle_pause_ = nullptr;
    HWND btn_timed_pause_ = nullptr;
    HWND btn_hide_tray_ = nullptr;

    HWND chk_fullscreen_ = nullptr;
    HWND chk_battery_ = nullptr;
    HWND edit_battery_pct_ = nullptr;
    HWND chk_start_min_ = nullptr;
    HWND chk_startup_ = nullptr;
    HWND chk_hotkey_ = nullptr;
    HWND btn_mode_continuous_ = nullptr;
    HWND btn_mode_pulsed_ = nullptr;

    HWND list_whitelist_ = nullptr;
    HWND btn_pick_running_ = nullptr;
    HWND btn_browse_exe_ = nullptr;
    HWND btn_remove_exe_ = nullptr;

    HWND btn_open_config_ = nullptr;
    HWND btn_reload_config_ = nullptr;
    HWND btn_exit_ = nullptr;
};

} // namespace keepalive::platform::win32
