#pragma once

#include "core/state_machine.hpp"
#include "platform/win32/win32_raii.hpp"

#include <windows.h>

#include <cstdint>
#include <string>

namespace keepalive::platform::win32 {

enum class TrayVisualState {
    Active,
    PausedAuto,
    PausedTimed,
    PausedManual
};

enum TrayMenuCommand : UINT {
    kCmdOpenSettings = 2001,
    kCmdTogglePause = 2002,
    kCmdTimedPause15 = 2003,
    kCmdTimedPause30 = 2004,
    kCmdTimedPause60 = 2005,
    kCmdCancelTimedPause = 2006,
    kCmdToggleFullscreen = 2007,
    kCmdToggleBattery = 2008,
    kCmdOpenConfig = 2009,
    kCmdReloadConfig = 2010,
    kCmdExit = 2011
};

class Win32TrayIcon {
public:
    static constexpr UINT kTrayCallbackMsg = WM_APP + 10;

    Win32TrayIcon() = default;
    ~Win32TrayIcon();

    Win32TrayIcon(const Win32TrayIcon&) = delete;
    Win32TrayIcon& operator=(const Win32TrayIcon&) = delete;

    bool Create(HWND owner_hwnd);
    bool Recreate();
    void Destroy();

    void Update(TrayVisualState visual_state, const std::string& tooltip_utf8);
    void ShowContextMenu(
        HWND owner_hwnd,
        const std::string& status_line,
        bool manual_paused,
        bool timed_paused,
        bool auto_pause_fullscreen,
        bool allow_on_battery) const;

    HICON GetIconHandle(TrayVisualState visual_state) const;

private:
    static UniqueIcon CreateStatusCircleIcon(BYTE r, BYTE g, BYTE b, int size_px);

    HWND owner_hwnd_ = nullptr;
    bool added_ = false;
    TrayVisualState last_visual_ = TrayVisualState::PausedManual;
    std::string last_tooltip_ = "KeepAlive";
    UniqueIcon icon_active_;
    UniqueIcon icon_paused_auto_;
    UniqueIcon icon_paused_timed_;
    UniqueIcon icon_paused_manual_;
};

} // namespace keepalive::platform::win32
