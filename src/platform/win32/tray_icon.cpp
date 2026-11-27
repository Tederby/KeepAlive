#include "platform/win32/tray_icon.hpp"

#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace keepalive::platform::win32 {

Win32TrayIcon::~Win32TrayIcon() {
    Destroy();
}

UniqueIcon Win32TrayIcon::CreateStatusCircleIcon(BYTE r, BYTE g, BYTE b, int size_px) {
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = size_px;
    bi.bV5Height = -size_px; // top-down DIB
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* bits = nullptr;
    HDC screen_dc = GetDC(nullptr);
    UniqueBitmap color_bmp(CreateDIBSection(
        screen_dc,
        reinterpret_cast<BITMAPINFO*>(&bi),
        DIB_RGB_COLORS,
        &bits,
        nullptr,
        0));
    ReleaseDC(nullptr, screen_dc);

    if (!color_bmp || bits == nullptr) {
        return {};
    }

    auto* pixels = static_cast<uint32_t*>(bits);
    const float center = (static_cast<float>(size_px) - 1.0f) * 0.5f;
    const float outer_r = static_cast<float>(size_px) * 0.44f;
    const float border_r = outer_r - 1.25f;

    for (int y = 0; y < size_px; ++y) {
        for (int x = 0; x < size_px; ++x) {
            const float dx = static_cast<float>(x) - center;
            const float dy = static_cast<float>(y) - center;
            const float dist = std::sqrt(dx * dx + dy * dy);

            float alpha_f = 0.0f;
            if (dist <= outer_r - 0.5f) {
                alpha_f = 1.0f;
            } else if (dist < outer_r + 0.5f) {
                alpha_f = outer_r + 0.5f - dist;
            }

            const BYTE a = static_cast<BYTE>(std::clamp(alpha_f * 255.0f, 0.0f, 255.0f));
            BYTE pr = r;
            BYTE pg = g;
            BYTE pb = b;

            // Subtle darker rim for legibility on both light and dark taskbars.
            if (dist > border_r) {
                pr = static_cast<BYTE>(r * 0.65f);
                pg = static_cast<BYTE>(g * 0.65f);
                pb = static_cast<BYTE>(b * 0.65f);
            }

            // Premultiplied BGRA
            const BYTE out_r = static_cast<BYTE>((static_cast<uint32_t>(pr) * a) / 255);
            const BYTE out_g = static_cast<BYTE>((static_cast<uint32_t>(pg) * a) / 255);
            const BYTE out_b = static_cast<BYTE>((static_cast<uint32_t>(pb) * a) / 255);

            pixels[y * size_px + x] =
                (static_cast<uint32_t>(a) << 24) |
                (static_cast<uint32_t>(out_r) << 16) |
                (static_cast<uint32_t>(out_g) << 8) |
                static_cast<uint32_t>(out_b);
        }
    }

    UniqueBitmap mask_bmp(CreateBitmap(size_px, size_px, 1, 1, nullptr));
    if (!mask_bmp) {
        return {};
    }

    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = mask_bmp.Get();
    ii.hbmColor = color_bmp.Get();
    return UniqueIcon(CreateIconIndirect(&ii));
}

bool Win32TrayIcon::Create(HWND owner_hwnd) {
    owner_hwnd_ = owner_hwnd;

    icon_active_ = CreateStatusCircleIcon(0, 230, 118, 32);       // LED Green (#00E676)
    icon_paused_auto_ = CreateStatusCircleIcon(255, 79, 0, 32);   // Safety Orange (#FF4F00)
    icon_paused_timed_ = CreateStatusCircleIcon(234, 179, 8, 32); // Hi-Vis Amber (#EAB308)
    icon_paused_manual_ = CreateStatusCircleIcon(107, 110, 117, 32); // Muted Steel (#6B6E75)

    return Recreate();
}

bool Win32TrayIcon::Recreate() {
    if (owner_hwnd_ == nullptr) {
        return false;
    }

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = owner_hwnd_;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = kTrayCallbackMsg;
    nid.hIcon = GetIconHandle(last_visual_);

    std::wstring tip = Utf8ToWide(last_tooltip_);
    if (tip.size() > 127) {
        tip.resize(127);
    }
    wcsncpy(nid.szTip, tip.c_str(), 127);
    nid.szTip[127] = L'\0';

    added_ = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
    return added_;
}

void Win32TrayIcon::Destroy() {
    if (added_ && owner_hwnd_ != nullptr) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = owner_hwnd_;
        nid.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        added_ = false;
    }
    icon_active_.Reset();
    icon_paused_auto_.Reset();
    icon_paused_timed_.Reset();
    icon_paused_manual_.Reset();
}

void Win32TrayIcon::Update(TrayVisualState visual_state, const std::string& tooltip_utf8) {
    last_visual_ = visual_state;
    last_tooltip_ = tooltip_utf8;
    if (!added_ || owner_hwnd_ == nullptr) {
        return;
    }
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = owner_hwnd_;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_TIP;
    nid.hIcon = GetIconHandle(visual_state);

    std::wstring tip = Utf8ToWide(tooltip_utf8);
    if (tip.size() > 127) {
        tip.resize(127);
    }
    wcsncpy(nid.szTip, tip.c_str(), 127);
    nid.szTip[127] = L'\0';

    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void Win32TrayIcon::ShowContextMenu(
    HWND owner_hwnd,
    const std::string& status_line,
    bool manual_paused,
    bool timed_paused,
    bool auto_pause_fullscreen,
    bool allow_on_battery) const {
    UniqueMenu menu(CreatePopupMenu());
    if (!menu) {
        return;
    }

    const std::wstring wstatus = Utf8ToWide("Status: " + status_line);
    AppendMenuW(menu.Get(), MF_STRING | MF_DISABLED | MF_GRAYED, 0, wstatus.c_str());
    AppendMenuW(menu.Get(), MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu.Get(), MF_STRING, kCmdOpenSettings, L"Open Control Panel");
    SetMenuDefaultItem(menu.Get(), kCmdOpenSettings, FALSE);
    AppendMenuW(
        menu.Get(),
        MF_STRING,
        kCmdTogglePause,
        (manual_paused || timed_paused) ? L"Resume KeepAlive" : L"Pause KeepAlive");

    HMENU timed_sub = CreatePopupMenu();
    if (timed_sub != nullptr) {
        AppendMenuW(timed_sub, MF_STRING, kCmdTimedPause15, L"15 minutes");
        AppendMenuW(timed_sub, MF_STRING, kCmdTimedPause30, L"30 minutes");
        AppendMenuW(timed_sub, MF_STRING, kCmdTimedPause60, L"1 hour");
        if (timed_paused) {
            AppendMenuW(timed_sub, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(timed_sub, MF_STRING, kCmdCancelTimedPause, L"Cancel Timed Pause");
        }
        // Ownership of timed_sub transfers to menu on AppendMenuW.
        AppendMenuW(menu.Get(), MF_POPUP, reinterpret_cast<UINT_PTR>(timed_sub), L"Timed Pause");
    }

    AppendMenuW(menu.Get(), MF_SEPARATOR, 0, nullptr);
    AppendMenuW(
        menu.Get(),
        MF_STRING | (auto_pause_fullscreen ? MF_CHECKED : MF_UNCHECKED),
        kCmdToggleFullscreen,
        L"Auto-Pause on Fullscreen Games");
    AppendMenuW(
        menu.Get(),
        MF_STRING | (allow_on_battery ? MF_CHECKED : MF_UNCHECKED),
        kCmdToggleBattery,
        L"Allow on Battery (DC)");
    AppendMenuW(menu.Get(), MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu.Get(), MF_STRING, kCmdOpenConfig, L"Open Config File");
    AppendMenuW(menu.Get(), MF_STRING, kCmdReloadConfig, L"Reload Config");
    AppendMenuW(menu.Get(), MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu.Get(), MF_STRING, kCmdExit, L"Exit");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(owner_hwnd);
    TrackPopupMenu(menu.Get(), TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, owner_hwnd, nullptr);
    PostMessageW(owner_hwnd, WM_NULL, 0, 0);
}

HICON Win32TrayIcon::GetIconHandle(TrayVisualState visual_state) const {
    switch (visual_state) {
        case TrayVisualState::Active:
            return icon_active_.Get();
        case TrayVisualState::PausedAuto:
            return icon_paused_auto_.Get();
        case TrayVisualState::PausedTimed:
            return icon_paused_timed_.Get();
        case TrayVisualState::PausedManual:
        default:
            return icon_paused_manual_.Get();
    }
}

} // namespace keepalive::platform::win32
