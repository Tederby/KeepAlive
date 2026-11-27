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
    PausedManual
};

enum TrayMenuCommand : UINT {
    kCmdOpenSettings = 2001,
    kCmdTogglePause = 2002,
    kCmdToggleFullscreen = 2003,
    kCmdToggleBattery = 2004,
    kCmdOpenConfig = 2005,
    kCmdReloadConfig = 2006,
    kCmdExit = 2007
};

class Win32TrayIcon {
public:
    static constexpr UINT kTrayCallbackMsg = WM_APP + 10;

    Win32TrayIcon() = default;
    ~Win32TrayIcon();

    Win32TrayIcon(const Win32TrayIcon&) = delete;
    Win32TrayIcon& operator=(const Win32TrayIcon&) = delete;

    bool Create(HWND owner_hwnd);
    void Destroy();

    void Update(TrayVisualState visual_state, const std::string& tooltip_utf8);
    void ShowContextMenu(
        HWND owner_hwnd,
        const std::string& status_line,
        bool manual_paused,
        bool auto_pause_fullscreen,
        bool allow_on_battery) const;

    HICON GetIconHandle(TrayVisualState visual_state) const;

private:
    static UniqueIcon CreateStatusCircleIcon(BYTE r, BYTE g, BYTE b, int size_px);

    HWND owner_hwnd_ = nullptr;
    bool added_ = false;
    UniqueIcon icon_active_;
    UniqueIcon icon_paused_auto_;
    UniqueIcon icon_paused_manual_;
};

} // namespace keepalive::platform::win32
