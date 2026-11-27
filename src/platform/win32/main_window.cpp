#include "platform/win32/main_window.hpp"

#include "platform/win32/startup_shortcut.hpp"

#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>

#include <algorithm>
#include <cwchar>
#include <vector>

namespace keepalive::platform::win32 {

namespace {

constexpr wchar_t kMainWindowClass[] = L"KeepAliveMainWindowClass";
constexpr wchar_t kPickerWindowClass[] = L"KeepAliveProcessPickerClass";
constexpr UINT_PTR kPollTimerId = 1;
constexpr int kGlobalHotkeyId = 1;

constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
constexpr DWORD kDwmwaBorderColor = 34;
constexpr DWORD kDwmwaCaptionColor = 35;
constexpr DWORD kDwmwaTextColor = 36;

constexpr int kClientLogicalW = 484;
constexpr int kClientLogicalH = 632;

enum ControlId : int {
    kCtrlTogglePause = 1001,
    kCtrlTimedPause = 1002,
    kCtrlHideTray = 1003,

    kCtrlChkFullscreen = 1010,
    kCtrlChkBattery = 1011,
    kCtrlEditBatteryPct = 1012,
    kCtrlChkStartMin = 1013,
    kCtrlChkStartup = 1014,
    kCtrlChkHotkey = 1015,
    kCtrlModeContinuous = 1016,
    kCtrlModePulsed = 1017,

    kCtrlListWhitelist = 1020,
    kCtrlBtnPickRunning = 1021,
    kCtrlBtnBrowseExe = 1022,
    kCtrlBtnRemoveExe = 1023,

    kCtrlBtnOpenConfig = 1030,
    kCtrlBtnReloadConfig = 1031,
    kCtrlBtnExit = 1032,

    kPickerSearchEdit = 3001,
    kPickerList = 3002,
    kPickerBtnAdd = 3003,
    kPickerBtnCancel = 3004
};

UINT QueryWindowDpi(HWND hwnd) {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 != nullptr) {
        auto fn = reinterpret_cast<GetDpiForWindowFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")));
        if (fn != nullptr) {
            const UINT d = fn(hwnd);
            if (d >= 96) {
                return d;
            }
        }
    }
    return 96;
}

bool IsSystemDarkModeEnabled() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    const LONG status = RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",
        RRF_RT_REG_DWORD,
        nullptr,
        &value,
        &size);
    return (status == ERROR_SUCCESS && value == 0);
}

int ScaleDpi(int px, UINT dpi) {
    return MulDiv(px, static_cast<int>(dpi), 96);
}

void ApplyDwmColors(HWND hwnd, const UiPalette& pal) {
    BOOL dark = pal.dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark));

    COLORREF caption = pal.chassis_bg;
    COLORREF text = pal.ink_primary;
    COLORREF border = pal.border_outer;
    DwmSetWindowAttribute(hwnd, kDwmwaCaptionColor, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd, kDwmwaTextColor, &text, sizeof(text));
    DwmSetWindowAttribute(hwnd, kDwmwaBorderColor, &border, sizeof(border));
}

HFONT CreateUiFont(int logical_px, UINT dpi, int weight, const wchar_t* primary_face, DWORD pitch_family) {
    return CreateFontW(
        -ScaleDpi(logical_px, dpi),
        0, 0, 0, weight, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, pitch_family, primary_face);
}

bool IsFontAvailable(const wchar_t* face_name) {
    struct Finder {
        bool found = false;
    } finder;
    HDC hdc = GetDC(nullptr);
    if (hdc == nullptr) {
        return false;
    }
    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    wcsncpy(lf.lfFaceName, face_name, LF_FACESIZE - 1);
    EnumFontFamiliesExW(
        hdc,
        &lf,
        [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM lp) -> int {
            reinterpret_cast<Finder*>(lp)->found = true;
            return 0;
        },
        reinterpret_cast<LPARAM>(&finder),
        0);
    ReleaseDC(nullptr, hdc);
    return finder.found;
}

const wchar_t* ResolveMonoFace() {
    static const wchar_t* face = IsFontAvailable(L"Cascadia Mono") ? L"Cascadia Mono" : L"Consolas";
    return face;
}

struct ProcessPickerState {
    std::vector<RunningProcessInfo> all_processes;
    std::vector<RunningProcessInfo> filtered;
    std::string chosen_exe;
    bool accepted = false;
    bool done = false;

    HWND search_hwnd = nullptr;
    HWND list_hwnd = nullptr;
    HWND btn_add = nullptr;
    HWND btn_cancel = nullptr;
    HWND hovered_ctrl = nullptr;

    UiPalette palette{};
    UniqueBrush brush_well;
    HFONT font_mono_xs = nullptr;
    HFONT font_mono_sm = nullptr;
    HFONT font_sans_sm = nullptr;
    UINT dpi = 96;
};

void PopulatePickerList(ProcessPickerState* st, const std::string& filter_lower) {
    st->filtered.clear();
    SendMessageW(st->list_hwnd, LB_RESETCONTENT, 0, 0);

    for (const auto& proc : st->all_processes) {
        if (!filter_lower.empty()) {
            const std::string lower_name = core::ToLowerAscii(proc.exe_name);
            if (lower_name.find(filter_lower) == std::string::npos) {
                continue;
            }
        }
        st->filtered.push_back(proc);
        const std::wstring wproc = Utf8ToWide(proc.exe_name);
        SendMessageW(st->list_hwnd, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wproc.c_str()));
    }

    if (!st->filtered.empty()) {
        SendMessageW(st->list_hwnd, LB_SETCURSEL, 0, 0);
    }
}

LRESULT CALLBACK PickerButtonHoverProc(
    HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR ref_data) {
    auto* st = reinterpret_cast<ProcessPickerState*>(ref_data);
    if (msg == WM_MOUSEMOVE) {
        if (st->hovered_ctrl != hwnd) {
            st->hovered_ctrl = hwnd;
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    } else if (msg == WM_MOUSELEAVE) {
        if (st->hovered_ctrl == hwnd) {
            st->hovered_ctrl = nullptr;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }
    return DefSubclassProc(hwnd, msg, wparam, lparam);
}

LRESULT CALLBACK PickerWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    auto* st = reinterpret_cast<ProcessPickerState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        st = static_cast<ProcessPickerState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return TRUE;
    }

    if (st == nullptr) {
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }

    auto accept_selection = [&]() {
        const LRESULT sel = SendMessageW(st->list_hwnd, LB_GETCURSEL, 0, 0);
        if (sel != LB_ERR && static_cast<size_t>(sel) < st->filtered.size()) {
            st->chosen_exe = st->filtered[static_cast<size_t>(sel)].exe_name;
            st->accepted = true;
            st->done = true;
            DestroyWindow(hwnd);
        }
    };

    switch (msg) {
        case WM_CREATE: {
            const int m = ScaleDpi(12, st->dpi);
            const int w = ScaleDpi(376, st->dpi);

            st->search_hwnd = CreateWindowExW(
                0, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                m, ScaleDpi(38, st->dpi), w, ScaleDpi(24, st->dpi),
                hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPickerSearchEdit)), nullptr, nullptr);
            SendMessageW(st->search_hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(st->font_mono_sm), TRUE);
            SendMessageW(st->search_hwnd, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"FILTER PROCESS NAME..."));

            st->list_hwnd = CreateWindowExW(
                0, L"LISTBOX", nullptr,
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | WS_BORDER |
                    LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
                m, ScaleDpi(70, st->dpi), w, ScaleDpi(252, st->dpi),
                hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPickerList)), nullptr, nullptr);
            SendMessageW(st->list_hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(st->font_mono_sm), TRUE);
            SendMessageW(st->list_hwnd, LB_SETITEMHEIGHT, 0, ScaleDpi(22, st->dpi));

            PopulatePickerList(st, "");

            st->btn_add = CreateWindowExW(
                0, L"BUTTON", L"[ + ADD SELECTED ]",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW | BS_DEFPUSHBUTTON,
                m + w - ScaleDpi(248, st->dpi), ScaleDpi(332, st->dpi), ScaleDpi(148, st->dpi), ScaleDpi(28, st->dpi),
                hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPickerBtnAdd)), nullptr, nullptr);
            SetWindowSubclass(st->btn_add, &PickerButtonHoverProc, 1, reinterpret_cast<DWORD_PTR>(st));

            st->btn_cancel = CreateWindowExW(
                0, L"BUTTON", L"[ CANCEL ]",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                m + w - ScaleDpi(94, st->dpi), ScaleDpi(332, st->dpi), ScaleDpi(94, st->dpi), ScaleDpi(28, st->dpi),
                hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPickerBtnCancel)), nullptr, nullptr);
            SetWindowSubclass(st->btn_cancel, &PickerButtonHoverProc, 1, reinterpret_cast<DWORD_PTR>(st));

            SetFocus(st->search_hwnd);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT cr{};
            GetClientRect(hwnd, &cr);
            FillSolidRect(hdc, cr, st->palette.chassis_bg);

            const int m = ScaleDpi(12, st->dpi);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, st->palette.ink_secondary);
            HGDIOBJ old_font = SelectObject(hdc, st->font_mono_xs);
            RECT hdr{m, ScaleDpi(10, st->dpi), cr.right - m, ScaleDpi(26, st->dpi)};
            DrawTextW(hdc, L"PROC.PICKER // WINDOWED APPS FIRST", -1, &hdr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            DrawDashedHLine(hdc, m, cr.right - m, ScaleDpi(30, st->dpi), st->palette.border_dashed);

            RECT foot{m, ScaleDpi(332, st->dpi), m + ScaleDpi(120, st->dpi), ScaleDpi(360, st->dpi)};
            const std::wstring count_lbl = std::to_wstring(st->filtered.size()) + L" SHOWN";
            DrawTextW(hdc, count_lbl.c_str(), -1, &foot, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            SelectObject(hdc, old_font);

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            HDC hdc = reinterpret_cast<HDC>(wparam);
            SetTextColor(hdc, st->palette.ink_primary);
            SetBkColor(hdc, st->palette.well_bg);
            return reinterpret_cast<LRESULT>(st->brush_well.Get());
        }

        case WM_DRAWITEM: {
            const auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lparam);
            if (dis->CtlID == kPickerList) {
                if (dis->itemID == static_cast<UINT>(-1) || dis->itemID >= st->filtered.size()) {
                    return TRUE;
                }
                const auto& proc = st->filtered[dis->itemID];
                const bool selected = (dis->itemState & ODS_SELECTED) != 0;
                const RECT rc = dis->rcItem;

                FillSolidRect(dis->hDC, rc, selected ? st->palette.list_sel_bg : st->palette.well_bg);
                if (selected) {
                    RECT bar{rc.left, rc.top, rc.left + ScaleDpi(2, st->dpi), rc.bottom};
                    FillSolidRect(dis->hDC, bar, st->palette.accent_orange);
                }

                SetBkMode(dis->hDC, TRANSPARENT);
                HGDIOBJ old_font = SelectObject(dis->hDC, st->font_mono_xs);
                RECT tag_rc{rc.left + ScaleDpi(8, st->dpi), rc.top, rc.left + ScaleDpi(50, st->dpi), rc.bottom};
                SetTextColor(dis->hDC, proc.has_visible_window ? st->palette.accent_green : st->palette.ink_dim);
                DrawTextW(dis->hDC, proc.has_visible_window ? L"[APP]" : L"[BG ]", -1, &tag_rc,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);

                SelectObject(dis->hDC, st->font_mono_sm);
                SetTextColor(dis->hDC, st->palette.ink_primary);
                RECT name_rc{rc.left + ScaleDpi(54, st->dpi), rc.top, rc.right - ScaleDpi(8, st->dpi), rc.bottom};
                const std::wstring wname = Utf8ToWide(proc.exe_name);
                DrawTextW(dis->hDC, wname.c_str(), -1, &name_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                SelectObject(dis->hDC, old_font);
                return TRUE;
            }

            if (dis->CtlType == ODT_BUTTON) {
                const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
                const bool hovered = (st->hovered_ctrl == dis->hwndItem);
                const bool is_add = (dis->CtlID == kPickerBtnAdd);
                const RECT rc = dis->rcItem;

                const COLORREF bg = pressed
                    ? st->palette.control_press_bg
                    : (hovered ? st->palette.control_hover_bg : st->palette.control_bg);
                FillSolidRect(dis->hDC, rc, bg);
                DrawBorderRect(dis->hDC, rc, (hovered && is_add) ? st->palette.accent_orange : st->palette.border_outer);

                if (hovered) {
                    RECT bar{rc.left + 1, rc.top + 1, rc.left + 1 + ScaleDpi(2, st->dpi), rc.bottom - 1};
                    FillSolidRect(dis->hDC, bar, is_add ? st->palette.accent_orange : st->palette.border_strong);
                }

                wchar_t txt[64] = {};
                GetWindowTextW(dis->hwndItem, txt, 64);
                SetBkMode(dis->hDC, TRANSPARENT);
                SetTextColor(dis->hDC, st->palette.ink_primary);
                HGDIOBJ old_font = SelectObject(dis->hDC, st->font_mono_xs);
                RECT text_rc = rc;
                DrawTextW(dis->hDC, txt, -1, &text_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(dis->hDC, old_font);
                return TRUE;
            }
            break;
        }

        case WM_COMMAND: {
            const int id = LOWORD(wparam);
            const int code = HIWORD(wparam);
            if (id == kPickerSearchEdit && code == EN_CHANGE) {
                wchar_t buf[128] = {};
                GetWindowTextW(st->search_hwnd, buf, 128);
                PopulatePickerList(st, core::ToLowerAscii(WideToUtf8(buf)));
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (id == kPickerBtnAdd || (id == kPickerList && code == LBN_DBLCLK)) {
                accept_selection();
                return 0;
            }
            if (id == kPickerBtnCancel) {
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }

        case WM_CLOSE:
            st->done = true;
            DestroyWindow(hwnd);
            return 0;

        default:
            break;
    }

    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

std::string ShowProcessPickerModal(
    HINSTANCE instance,
    HWND parent,
    const UiPalette& palette,
    HFONT font_mono_xs,
    HFONT font_mono_sm,
    HFONT font_sans_sm,
    UINT dpi,
    std::vector<RunningProcessInfo> running_processes) {
    static bool picker_class_registered = false;
    if (!picker_class_registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &PickerWndProc;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kPickerWindowClass;
        RegisterClassExW(&wc);
        picker_class_registered = true;
    }

    ProcessPickerState state;
    state.all_processes = std::move(running_processes);
    state.palette = palette;
    state.brush_well.Reset(CreateSolidBrush(palette.well_bg));
    state.font_mono_xs = font_mono_xs;
    state.font_mono_sm = font_mono_sm;
    state.font_sans_sm = font_sans_sm;
    state.dpi = dpi;

    RECT rc = {0, 0, ScaleDpi(400, dpi), ScaleDpi(372, dpi)};
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    AdjustWindowRectEx(&rc, style, FALSE, WS_EX_DLGMODALFRAME);

    RECT parent_rc{};
    GetWindowRect(parent, &parent_rc);
    const int width = rc.right - rc.left;
    const int height = rc.bottom - rc.top;
    const int x = parent_rc.left + ((parent_rc.right - parent_rc.left) - width) / 2;
    const int y = parent_rc.top + ((parent_rc.bottom - parent_rc.top) - height) / 2;

    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        kPickerWindowClass,
        L"KEEPALIVE // PICK PROCESS",
        style,
        x, y, width, height,
        parent,
        nullptr,
        instance,
        &state);

    if (dlg == nullptr) {
        return {};
    }

    ApplyDwmColors(dlg, palette);
    EnableWindow(parent, FALSE);
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);

    MSG msg{};
    while (!state.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            state.done = true;
            DestroyWindow(dlg);
            break;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            SendMessageW(dlg, WM_COMMAND, MAKEWPARAM(kPickerBtnAdd, BN_CLICKED), 0);
            continue;
        }
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);

    return state.accepted ? state.chosen_exe : std::string{};
}

} // namespace

MainWindow::MainWindow(
    HINSTANCE instance,
    UINT show_existing_msg,
    std::filesystem::path exe_path,
    std::filesystem::path config_path,
    core::Config initial_config,
    std::string startup_config_error,
    IWorkerPool& worker_pool,
    IPowerMonitor& power_monitor,
    IProcessMonitor& process_monitor)
    : instance_(instance),
      show_existing_msg_(show_existing_msg),
      exe_path_(std::move(exe_path)),
      config_path_(std::move(config_path)),
      config_(std::move(initial_config)),
      startup_config_error_(std::move(startup_config_error)),
      config_load_failed_on_boot_(!startup_config_error_.empty()),
      worker_pool_(worker_pool),
      power_monitor_(power_monitor),
      process_monitor_(process_monitor) {}

MainWindow::~MainWindow() {
    if (hotkey_registered_ && hwnd_ != nullptr) {
        UnregisterHotKey(hwnd_, kGlobalHotkeyId);
        hotkey_registered_ = false;
    }
    tray_.Destroy();
}

int MainWindow::Scale(int logical_px) const {
    return ScaleDpi(logical_px, dpi_);
}

void MainWindow::RefreshThemeResources() {
    palette_ = MakeUtilitarianPalette(IsSystemDarkModeEnabled());
    brush_chassis_.Reset(CreateSolidBrush(palette_.chassis_bg));
    brush_module_.Reset(CreateSolidBrush(palette_.module_bg));
    brush_well_.Reset(CreateSolidBrush(palette_.well_bg));
}

void MainWindow::ApplyWindowChromeTheme() {
    if (hwnd_ != nullptr) {
        ApplyDwmColors(hwnd_, palette_);
    }
}

void MainWindow::RecreateFonts() {
    const wchar_t* mono = ResolveMonoFace();
    font_mono_xs_.Reset(CreateUiFont(10, dpi_, FW_NORMAL, mono, FIXED_PITCH | FF_MODERN));
    font_mono_sm_.Reset(CreateUiFont(12, dpi_, FW_NORMAL, mono, FIXED_PITCH | FF_MODERN));
    font_mono_md_.Reset(CreateUiFont(13, dpi_, FW_SEMIBOLD, mono, FIXED_PITCH | FF_MODERN));
    font_sans_sm_.Reset(CreateUiFont(12, dpi_, FW_NORMAL, L"Segoe UI", DEFAULT_PITCH | FF_SWISS));
    font_sans_bold_.Reset(CreateUiFont(15, dpi_, FW_SEMIBOLD, L"Segoe UI", DEFAULT_PITCH | FF_SWISS));

    if (edit_battery_pct_ != nullptr) {
        SendMessageW(edit_battery_pct_, WM_SETFONT, reinterpret_cast<WPARAM>(font_mono_sm_.Get()), TRUE);
    }
    if (list_whitelist_ != nullptr) {
        SendMessageW(list_whitelist_, WM_SETFONT, reinterpret_cast<WPARAM>(font_mono_sm_.Get()), TRUE);
        SendMessageW(list_whitelist_, LB_SETITEMHEIGHT, 0, Scale(22));
    }
}

LRESULT CALLBACK MainWindow::HoverButtonSubclassProc(
    HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR ref_data) {
    auto* self = reinterpret_cast<MainWindow*>(ref_data);
    if (msg == WM_MOUSEMOVE) {
        if (self->hovered_ctrl_ != hwnd) {
            self->hovered_ctrl_ = hwnd;
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    } else if (msg == WM_MOUSELEAVE) {
        if (self->hovered_ctrl_ == hwnd) {
            self->hovered_ctrl_ = nullptr;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }
    return DefSubclassProc(hwnd, msg, wparam, lparam);
}

void MainWindow::AttachHoverSubclass(HWND ctrl) {
    if (ctrl != nullptr) {
        SetWindowSubclass(ctrl, &MainWindow::HoverButtonSubclassProc, 1, reinterpret_cast<DWORD_PTR>(this));
    }
}

bool MainWindow::Create(bool start_minimized) {
    taskbar_created_msg_ = RegisterWindowMessageW(L"TaskbarCreated");
    host_info_ = QueryHostSystemInfo();
    RefreshThemeResources();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &MainWindow::WndProc;
    wc.hInstance = instance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kMainWindowClass;
    RegisterClassExW(&wc);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    // Top-level window (never HWND_MESSAGE) so WM_POWERBROADCAST is delivered even when hidden.
    hwnd_ = CreateWindowExW(
        0,
        kMainWindowClass,
        L"KEEPALIVE // CPU GUARD",
        style,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        500,
        660,
        nullptr,
        nullptr,
        instance_,
        this);

    if (hwnd_ == nullptr) {
        return false;
    }

    dpi_ = QueryWindowDpi(hwnd_);
    RecreateFonts();

    RECT rc = {0, 0, Scale(kClientLogicalW), Scale(kClientLogicalH)};
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    const int win_w = rc.right - rc.left;
    const int win_h = rc.bottom - rc.top;

    POINT cursor_pt{};
    GetCursorPos(&cursor_pt);
    HMONITOR mon = MonitorFromPoint(cursor_pt, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT work_rc{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (GetMonitorInfoW(mon, &mi)) {
        work_rc = mi.rcWork;
    }

    const int pos_x = work_rc.left + ((work_rc.right - work_rc.left) - win_w) / 2;
    const int pos_y = work_rc.top + ((work_rc.bottom - work_rc.top) - win_h) / 2;
    SetWindowPos(hwnd_, nullptr, pos_x, pos_y, win_w, win_h, SWP_NOZORDER);

    ApplyWindowChromeTheme();
    CreateChildControls();
    LayoutControls();

    startup_enabled_ = IsStartupShortcutEnabled();
    PopulateControlsFromConfig();

    tray_.Create(hwnd_);
    SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(tray_.GetIconHandle(TrayVisualState::Active)));
    SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(tray_.GetIconHandle(TrayVisualState::Active)));

    worker_pool_.SetWorkloadMode(config_.workload_mode);
    SyncGlobalHotkey();
    EvaluateAndApplyPolicy();
    RestartPollTimer();

    if (start_minimized) {
        ShowWindow(hwnd_, SW_HIDE);
    } else {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    }

    if (config_load_failed_on_boot_) {
        const std::wstring wmsg =
            L"Existing config.json could not be parsed and default settings are currently active.\n\n"
            L"Error: " + Utf8ToWide(startup_config_error_) +
            L"\n\nFix config.json and click RELOAD, or change a setting to overwrite it with valid defaults.";
        MessageBoxW(hwnd_, wmsg.c_str(), L"KeepAlive - Config Warning", MB_OK | MB_ICONWARNING);
    }

    return true;
}

int MainWindow::RunMessageLoop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd_, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return static_cast<int>(msg.wParam);
}

void MainWindow::CreateChildControls() {
    auto make_btn = [&](int id, const wchar_t* text) -> HWND {
        HWND h = CreateWindowExW(
            0, L"BUTTON", text,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 10, 10,
            hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
        AttachHoverSubclass(h);
        return h;
    };

    // MOD.01 actions
    btn_toggle_pause_ = make_btn(kCtrlTogglePause, L"PAUSE");
    btn_timed_pause_ = make_btn(kCtrlTimedPause, L"TIMED v");
    btn_hide_tray_ = make_btn(kCtrlHideTray, L"-> TRAY");

    // MOD.02 policy rocker switches & mode selector
    chk_fullscreen_ = make_btn(kCtrlChkFullscreen, L"AUTO-PAUSE FULLSCREEN D3D");
    chk_battery_ = make_btn(kCtrlChkBattery, L"ALLOW ON BATTERY (DC)");

    edit_battery_pct_ = CreateWindowExW(
        0, L"EDIT", L"25",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_CENTER,
        0, 0, 10, 10,
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlEditBatteryPct)), instance_, nullptr);
    SendMessageW(edit_battery_pct_, WM_SETFONT, reinterpret_cast<WPARAM>(font_mono_sm_.Get()), TRUE);
    SendMessageW(edit_battery_pct_, EM_SETLIMITTEXT, 3, 0);

    chk_start_min_ = make_btn(kCtrlChkStartMin, L"START MINIMIZED TO TRAY");
    chk_startup_ = make_btn(kCtrlChkStartup, L"START WITH WINDOWS (OPT-IN)");
    chk_hotkey_ = make_btn(kCtrlChkHotkey, L"GLOBAL HOTKEY (CTRL+ALT+K)");

    btn_mode_continuous_ = make_btn(kCtrlModeContinuous, L"CONTINUOUS (C6=0%)");
    btn_mode_pulsed_ = make_btn(kCtrlModePulsed, L"PULSED (EXP)");

    // MOD.03 whitelist list & buttons
    list_whitelist_ = CreateWindowExW(
        0, L"LISTBOX", nullptr,
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | WS_BORDER |
            LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
        0, 0, 10, 10,
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlListWhitelist)), instance_, nullptr);
    SendMessageW(list_whitelist_, WM_SETFONT, reinterpret_cast<WPARAM>(font_mono_sm_.Get()), TRUE);
    SendMessageW(list_whitelist_, LB_SETITEMHEIGHT, 0, Scale(22));

    btn_pick_running_ = make_btn(kCtrlBtnPickRunning, L"+ RUNNING APP");
    btn_browse_exe_ = make_btn(kCtrlBtnBrowseExe, L"+ BROWSE .EXE");
    btn_remove_exe_ = make_btn(kCtrlBtnRemoveExe, L"- REMOVE");

    // SYS.04 footer controls
    btn_open_config_ = make_btn(kCtrlBtnOpenConfig, L"CONFIG.JSON");
    btn_reload_config_ = make_btn(kCtrlBtnReloadConfig, L"RELOAD");
    btn_exit_ = make_btn(kCtrlBtnExit, L"EXIT");
}

void MainWindow::LayoutControls() {
    auto place = [&](HWND h, int x, int y, int w, int h_px) {
        if (h != nullptr) {
            MoveWindow(h, Scale(x), Scale(y), Scale(w), Scale(h_px), TRUE);
        }
    };

    // MOD.01 actions (y=114, h=32)
    place(btn_toggle_pause_, 20, 114, 178, 32);
    place(btn_timed_pause_, 204, 114, 124, 32);
    place(btn_hide_tray_, 334, 114, 130, 32);

    // MOD.02 policy rows (y=193..335)
    place(chk_fullscreen_, 20, 193, 444, 26);
    place(chk_battery_, 20, 222, 308, 26);
    place(edit_battery_pct_, 388, 223, 52, 24);
    place(chk_start_min_, 20, 251, 444, 26);
    place(chk_startup_, 20, 280, 444, 26);
    place(chk_hotkey_, 20, 309, 444, 26);

    // MOD.02 workload segmented selector (y=348, h=26)
    place(btn_mode_continuous_, 136, 348, 162, 26);
    place(btn_mode_pulsed_, 302, 348, 162, 26);

    // MOD.03 whitelist (y=418..567)
    place(list_whitelist_, 20, 418, 444, 114);
    place(btn_pick_running_, 20, 539, 166, 28);
    place(btn_browse_exe_, 192, 539, 140, 28);
    place(btn_remove_exe_, 338, 539, 126, 28);

    // SYS.04 footer (y=588, h=28)
    place(btn_open_config_, 18, 588, 116, 28);
    place(btn_reload_config_, 140, 588, 86, 28);
    place(btn_exit_, 392, 588, 74, 28);
}

void MainWindow::PaintWindow(HDC hdc) {
    RECT client{};
    GetClientRect(hwnd_, &client);
    const int cw = client.right - client.left;
    const int ch = client.bottom - client.top;
    if (cw <= 0 || ch <= 0) {
        return;
    }

    HDC mem_dc = CreateCompatibleDC(hdc);
    UniqueBitmap mem_bmp(CreateCompatibleBitmap(hdc, cw, ch));
    HGDIOBJ old_bmp = SelectObject(mem_dc, mem_bmp.Get());

    // 1. Chassis background
    FillSolidRect(mem_dc, client, palette_.chassis_bg);

    auto draw_module_frame = [&](int x, int y, int w, int h, const wchar_t* title_l, const wchar_t* title_r, bool brackets) {
        RECT box{Scale(x), Scale(y), Scale(x + w), Scale(y + h)};
        FillSolidRect(mem_dc, box, palette_.module_bg);
        DrawBorderRect(mem_dc, box, palette_.border_outer);

        const int hdr_bottom = Scale(y + 22);
        DrawDashedHLine(mem_dc, box.left + 1, box.right - 1, hdr_bottom, palette_.border_dashed);

        SetBkMode(mem_dc, TRANSPARENT);
        HGDIOBJ old_font = SelectObject(mem_dc, font_mono_xs_.Get());
        SetTextColor(mem_dc, palette_.ink_secondary);

        RECT hl{box.left + Scale(10), box.top, box.right - Scale(10), hdr_bottom};
        DrawTextW(mem_dc, title_l, -1, &hl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        DrawTextW(mem_dc, title_r, -1, &hl, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(mem_dc, old_font);

        if (brackets) {
            DrawCornerBrackets(mem_dc, box, Scale(6), palette_.border_strong);
        }
    };

    // MOD.01 // LIVE TELEMETRY with real detected CPU brand and core topology
    const std::wstring cpu_header =
        Utf8ToWide(host_info_.cpu_brand_short) + L" // " +
        std::to_wstring(host_info_.physical_cores) + L"C/" +
        std::to_wstring(host_info_.logical_threads) + L"T";
    draw_module_frame(10, 10, 464, 148, L"MOD.01 // TELEMETRY", cpu_header.c_str(), true);

    // Recessed LCD telemetry well inside MOD.01
    RECT lcd{Scale(20), Scale(40), Scale(464), Scale(104)};
    FillSolidRect(mem_dc, lcd, palette_.well_bg);
    DrawBorderRect(mem_dc, lcd, palette_.border_outer);

    COLORREF led_color = palette_.accent_steel;
    const wchar_t* badge_txt = L"[ STANDBY ]";
    std::wstring headline = L"PAUSED  //  MANUAL";
    if (current_decision_.active) {
        led_color = palette_.accent_green;
        badge_txt = L"[ NOMINAL ]";
        headline = L"ACTIVE  //  C6 LOCKED";
    } else {
        switch (current_decision_.reason) {
            case core::PauseReason::SystemSuspend:
                led_color = palette_.accent_amber;
                badge_txt = L"[ SUSPEND ]";
                headline = L"PAUSED  //  SYSTEM SUSPEND";
                break;
            case core::PauseReason::TimedPause:
                led_color = palette_.accent_amber;
                badge_txt = L"[ TIMED ]";
                headline = L"PAUSED  //  TIMER " + Utf8ToWide(current_decision_.detail);
                break;
            case core::PauseReason::GameWhitelist:
                led_color = palette_.accent_orange;
                badge_txt = L"[ GAME ]";
                headline = L"PAUSED  //  " + Utf8ToWide(current_decision_.detail);
                break;
            case core::PauseReason::FullscreenD3D:
                led_color = palette_.accent_orange;
                badge_txt = L"[ FULLSCR ]";
                headline = L"PAUSED  //  FULLSCREEN D3D";
                break;
            case core::PauseReason::BatteryDC:
                led_color = palette_.accent_orange;
                badge_txt = L"[ DC PWR ]";
                headline = L"PAUSED  //  ON BATTERY";
                break;
            case core::PauseReason::BatteryLow:
                led_color = palette_.accent_orange;
                badge_txt = L"[ LOW BAT ]";
                headline = L"PAUSED  //  BATTERY " + Utf8ToWide(current_decision_.detail);
                break;
            case core::PauseReason::Manual:
            case core::PauseReason::None:
            default:
                led_color = palette_.accent_steel;
                badge_txt = L"[ MANUAL ]";
                headline = L"PAUSED  //  MANUAL OVERRIDE";
                break;
        }
    }

    DrawLedDot(mem_dc, Scale(34), Scale(57), Scale(4), led_color, palette_.border_strong);

    SetBkMode(mem_dc, TRANSPARENT);
    HGDIOBJ old_font = SelectObject(mem_dc, font_sans_bold_.Get());
    SetTextColor(mem_dc, palette_.ink_primary);
    RECT head_rc{Scale(48), Scale(45), Scale(358), Scale(70)};
    DrawTextW(mem_dc, headline.c_str(), -1, &head_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    SelectObject(mem_dc, font_mono_xs_.Get());
    SetTextColor(mem_dc, led_color);
    RECT badge_rc{Scale(360), Scale(45), Scale(454), Scale(70)};
    DrawTextW(mem_dc, badge_txt, -1, &badge_rc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    DrawDashedHLine(mem_dc, lcd.left + 1, lcd.right - 1, Scale(74), palette_.border_dashed);

    // 3-column tabular telemetry strip
    SelectObject(mem_dc, font_mono_xs_.Get());
    SetTextColor(mem_dc, palette_.ink_secondary);

    const uint32_t total_threads = worker_pool_.CoreCount();
    const std::wstring col1 = current_decision_.active
        ? (L"THREADS: " + std::to_wstring(total_threads) + L"/" + std::to_wstring(total_threads) + L" ON")
        : (L"THREADS: 0/" + std::to_wstring(total_threads) + L" IDLE");
    const std::wstring col2 = last_power_.on_ac_power
        ? L"PWR: AC ONLINE"
        : (L"PWR: DC " + std::to_wstring(last_power_.battery_percent) + L"%");
    const std::wstring col3 = timed_pause_active_
        ? (L"REM: " + Utf8ToWide(core::FormatCountdownMmSs(RemainingTimedPauseSeconds())))
        : (L"POLL: " + std::to_wstring(config_.poll_interval_ms) + L"MS");

    RECT c1{Scale(30), Scale(78), Scale(176), Scale(100)};
    RECT c2{Scale(178), Scale(78), Scale(332), Scale(100)};
    RECT c3{Scale(334), Scale(78), Scale(454), Scale(100)};
    DrawTextW(mem_dc, col1.c_str(), -1, &c1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(mem_dc, col2.c_str(), -1, &c2, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    DrawTextW(mem_dc, col3.c_str(), -1, &c3, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    // MOD.02 // POLICY SWITCHES
    draw_module_frame(10, 164, 464, 218, L"MOD.02 // POLICY SWITCHES", L"5 RELAYS // 1 SELECTOR", false);

    // MIN% battery threshold zone next to Allow-on-Battery switch
    RECT bat_zone{Scale(334), Scale(222), Scale(464), Scale(248)};
    if (!config_.allow_on_battery) {
        FillDiagonalHatch(mem_dc, bat_zone, palette_.well_bg, palette_.hatch_line, Scale(6));
    } else {
        FillSolidRect(mem_dc, bat_zone, palette_.well_bg);
    }
    DrawBorderRect(mem_dc, bat_zone, palette_.border_outer);

    SelectObject(mem_dc, font_mono_xs_.Get());
    SetTextColor(mem_dc, config_.allow_on_battery ? palette_.ink_secondary : palette_.ink_dim);
    RECT min_lbl{Scale(340), Scale(222), Scale(386), Scale(248)};
    DrawTextW(mem_dc, L"MIN%", -1, &min_lbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT pct_lbl{Scale(442), Scale(222), Scale(460), Scale(248)};
    DrawTextW(mem_dc, L"%", -1, &pct_lbl, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Divider & Workload label inside MOD.02
    DrawDashedHLine(mem_dc, Scale(20), Scale(464), Scale(341), palette_.border_dashed);
    SetTextColor(mem_dc, palette_.ink_secondary);
    RECT mode_lbl{Scale(20), Scale(348), Scale(130), Scale(374)};
    DrawTextW(mem_dc, L"WORKLOAD MODE", -1, &mode_lbl, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // MOD.03 // PAUSE WHITELIST
    const std::wstring wl_meta = std::to_wstring(config_.game_whitelist.size()) + L" ENTRIES // EXACT .EXE";
    draw_module_frame(10, 388, 464, 188, L"MOD.03 // PAUSE WHITELIST", wl_meta.c_str(), false);

    // SYS.04 // FOOTER BAR
    RECT foot{Scale(10), Scale(582), Scale(474), Scale(622)};
    FillSolidRect(mem_dc, foot, palette_.module_bg);
    DrawBorderRect(mem_dc, foot, palette_.border_outer);
    DrawRegistrationCrosshair(mem_dc, Scale(10), Scale(161), Scale(2), palette_.border_strong);
    DrawRegistrationCrosshair(mem_dc, Scale(474), Scale(161), Scale(2), palette_.border_strong);
    DrawRegistrationCrosshair(mem_dc, Scale(10), Scale(385), Scale(2), palette_.border_strong);
    DrawRegistrationCrosshair(mem_dc, Scale(474), Scale(385), Scale(2), palette_.border_strong);

#ifndef KEEPALIVE_VERSION_STRING
#define KEEPALIVE_VERSION_STRING "0.2.0"
#endif
    const std::wstring footer_meta =
        L"v" + Utf8ToWide(KEEPALIVE_VERSION_STRING) + L" // PID " + std::to_wstring(host_info_.process_id);
    SelectObject(mem_dc, font_mono_xs_.Get());
    SetTextColor(mem_dc, palette_.ink_dim);
    RECT stamp{Scale(234), Scale(582), Scale(384), Scale(622)};
    DrawTextW(mem_dc, footer_meta.c_str(), -1, &stamp, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    SelectObject(mem_dc, old_font);

    BitBlt(hdc, 0, 0, cw, ch, mem_dc, 0, 0, SRCCOPY);
    SelectObject(mem_dc, old_bmp);
    DeleteDC(mem_dc);
}

void MainWindow::DrawOwnerRockerSwitch(const DRAWITEMSTRUCT* dis, const wchar_t* label, bool checked, bool enabled) {
    const RECT rc = dis->rcItem;
    const bool hovered = (hovered_ctrl_ == dis->hwndItem);
    const bool pressed = (dis->itemState & ODS_SELECTED) != 0;

    const COLORREF bg = pressed
        ? palette_.control_press_bg
        : (hovered ? palette_.control_hover_bg : palette_.well_bg);
    FillSolidRect(dis->hDC, rc, bg);
    DrawBorderRect(dis->hDC, rc, hovered ? palette_.border_strong : palette_.border_outer);

    // Left 2px indicator bar on hover or ON state
    if (checked || hovered) {
        RECT bar{rc.left + 1, rc.top + 1, rc.left + 1 + Scale(2), rc.bottom - 1};
        FillSolidRect(dis->hDC, bar, hovered ? palette_.accent_orange : palette_.accent_green);
    }

    // Label
    SetBkMode(dis->hDC, TRANSPARENT);
    HGDIOBJ old_font = SelectObject(dis->hDC, font_mono_xs_.Get());
    SetTextColor(dis->hDC, enabled ? palette_.ink_primary : palette_.ink_dim);
    RECT lbl_rc{rc.left + Scale(10), rc.top, rc.right - Scale(64), rc.bottom};
    DrawTextW(dis->hDC, label, -1, &lbl_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    // Right physical rocker housing [ ON ] / [ OFF ]
    RECT rock{rc.right - Scale(56), rc.top + Scale(4), rc.right - Scale(6), rc.bottom - Scale(4)};
    if (checked) {
        FillSolidRect(dis->hDC, rock, palette_.control_bg);
        DrawBorderRect(dis->hDC, rock, palette_.accent_green);
        DrawLedDot(dis->hDC, rock.left + Scale(9), (rock.top + rock.bottom) / 2, Scale(3),
                   palette_.accent_green, palette_.accent_green);
        SetTextColor(dis->hDC, palette_.accent_green);
        RECT txt{rock.left + Scale(16), rock.top, rock.right - Scale(2), rock.bottom};
        DrawTextW(dis->hDC, L"ON", -1, &txt, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        FillDiagonalHatch(dis->hDC, rock, palette_.chassis_bg, palette_.hatch_line, Scale(5));
        DrawBorderRect(dis->hDC, rock, palette_.border_outer);
        DrawLedDot(dis->hDC, rock.left + Scale(9), (rock.top + rock.bottom) / 2, Scale(3),
                   palette_.accent_steel, palette_.border_strong);
        SetTextColor(dis->hDC, palette_.ink_secondary);
        RECT txt{rock.left + Scale(16), rock.top, rock.right - Scale(2), rock.bottom};
        DrawTextW(dis->hDC, L"OFF", -1, &txt, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    if (dis->itemState & ODS_FOCUS) {
        RECT focus_rc = rc;
        InflateRect(&focus_rc, -2, -2);
        DrawFocusRect(dis->hDC, &focus_rc);
    }

    SelectObject(dis->hDC, old_font);
}

void MainWindow::DrawOwnerButton(const DRAWITEMSTRUCT* dis) {
    const int id = static_cast<int>(dis->CtlID);
    switch (id) {
        case kCtrlChkFullscreen:
            DrawOwnerRockerSwitch(dis, L"AUTO-PAUSE FULLSCREEN D3D", config_.auto_pause_on_fullscreen_d3d, true);
            return;
        case kCtrlChkBattery:
            DrawOwnerRockerSwitch(dis, L"ALLOW ON BATTERY (DC)", config_.allow_on_battery, true);
            return;
        case kCtrlChkStartMin:
            DrawOwnerRockerSwitch(dis, L"START MINIMIZED TO TRAY", config_.start_minimized, true);
            return;
        case kCtrlChkStartup:
            DrawOwnerRockerSwitch(dis, L"START WITH WINDOWS (OPT-IN)", startup_enabled_, true);
            return;
        case kCtrlChkHotkey:
            DrawOwnerRockerSwitch(dis, L"GLOBAL HOTKEY (CTRL+ALT+K)", config_.enable_hotkey, true);
            return;
        default:
            break;
    }

    const RECT rc = dis->rcItem;
    const bool hovered = (hovered_ctrl_ == dis->hwndItem);
    const bool pressed = (dis->itemState & ODS_SELECTED) != 0;

    // Segmented mode selector buttons
    if (id == kCtrlModeContinuous || id == kCtrlModePulsed) {
        const bool is_selected =
            (id == kCtrlModeContinuous && config_.workload_mode == core::WorkloadMode::Continuous) ||
            (id == kCtrlModePulsed && config_.workload_mode == core::WorkloadMode::Pulsed);

        FillSolidRect(dis->hDC, rc, is_selected ? palette_.control_bg : (hovered ? palette_.control_hover_bg : palette_.well_bg));
        DrawBorderRect(dis->hDC, rc, is_selected ? palette_.accent_orange : (hovered ? palette_.border_strong : palette_.border_outer));

        if (is_selected) {
            RECT top_bar{rc.left + 1, rc.top + 1, rc.right - 1, rc.top + 1 + Scale(2)};
            FillSolidRect(dis->hDC, top_bar, palette_.accent_orange);
        }

        wchar_t label[64] = {};
        GetWindowTextW(dis->hwndItem, label, 64);
        SetBkMode(dis->hDC, TRANSPARENT);
        HGDIOBJ old_font = SelectObject(dis->hDC, font_mono_xs_.Get());
        SetTextColor(dis->hDC, is_selected ? palette_.ink_primary : palette_.ink_secondary);
        RECT txt = rc;
        DrawTextW(dis->hDC, label, -1, &txt, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dis->hDC, old_font);
        return;
    }

    // Standard industrial apparatus action button
    const bool is_primary = (id == kCtrlTogglePause);
    const bool is_danger = (id == kCtrlBtnExit);

    const COLORREF bg = pressed
        ? palette_.control_press_bg
        : (hovered ? palette_.control_hover_bg : palette_.control_bg);
    FillSolidRect(dis->hDC, rc, bg);

    COLORREF border_col = palette_.border_outer;
    if (hovered) {
        border_col = (is_primary || is_danger) ? palette_.accent_orange : palette_.border_strong;
    } else if (is_primary) {
        border_col = palette_.border_strong;
    }
    DrawBorderRect(dis->hDC, rc, border_col);

    if (hovered) {
        RECT left_bar{rc.left + 1, rc.top + 1, rc.left + 1 + Scale(2), rc.bottom - 1};
        FillSolidRect(dis->hDC, left_bar, palette_.accent_orange);
    }

    if (is_primary) {
        const COLORREF dot_col = (manual_pause_ || timed_pause_active_)
            ? palette_.accent_orange
            : palette_.accent_green;
        DrawLedDot(dis->hDC, rc.left + Scale(14), (rc.top + rc.bottom) / 2, Scale(3), dot_col, dot_col);
    }

    wchar_t raw_txt[64] = {};
    GetWindowTextW(dis->hwndItem, raw_txt, 64);
    const std::wstring bracketed = hovered
        ? (std::wstring(L"[") + raw_txt + L"]")
        : (std::wstring(L"[ ") + raw_txt + L" ]");

    SetBkMode(dis->hDC, TRANSPARENT);
    HGDIOBJ old_font = SelectObject(dis->hDC, font_mono_xs_.Get());
    SetTextColor(dis->hDC, (is_danger && hovered) ? palette_.accent_orange : palette_.ink_primary);
    RECT txt_rc = rc;
    if (is_primary) {
        txt_rc.left += Scale(14);
    }
    DrawTextW(dis->hDC, bracketed.c_str(), -1, &txt_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    if (dis->itemState & ODS_FOCUS) {
        RECT focus_rc = rc;
        InflateRect(&focus_rc, -2, -2);
        DrawFocusRect(dis->hDC, &focus_rc);
    }

    SelectObject(dis->hDC, old_font);
}

void MainWindow::DrawOwnerWhitelistItem(const DRAWITEMSTRUCT* dis) {
    if (dis->itemID == static_cast<UINT>(-1) || dis->itemID >= config_.game_whitelist.size()) {
        return;
    }
    const RECT rc = dis->rcItem;
    const bool selected = (dis->itemState & ODS_SELECTED) != 0;
    const std::string& entry = config_.game_whitelist[dis->itemID];
    const bool is_triggering =
        (current_decision_.reason == core::PauseReason::GameWhitelist) &&
        (core::ToLowerAscii(entry) == core::ToLowerAscii(current_decision_.detail));

    FillSolidRect(dis->hDC, rc, selected ? palette_.list_sel_bg : palette_.well_bg);
    if (selected || is_triggering) {
        RECT bar{rc.left, rc.top, rc.left + Scale(2), rc.bottom};
        FillSolidRect(dis->hDC, bar, palette_.accent_orange);
    }

    SetBkMode(dis->hDC, TRANSPARENT);
    HGDIOBJ old_font = SelectObject(dis->hDC, font_mono_xs_.Get());
    SetTextColor(dis->hDC, palette_.ink_dim);

    wchar_t idx_buf[8] = {};
    swprintf(idx_buf, 8, L"%02u", dis->itemID + 1);
    RECT idx_rc{rc.left + Scale(8), rc.top, rc.left + Scale(30), rc.bottom};
    DrawTextW(dis->hDC, idx_buf, -1, &idx_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    SelectObject(dis->hDC, font_mono_sm_.Get());
    SetTextColor(dis->hDC, palette_.ink_primary);
    RECT name_rc{
        rc.left + Scale(34),
        rc.top,
        rc.right - (is_triggering ? Scale(82) : Scale(8)),
        rc.bottom};
    const std::wstring wname = Utf8ToWide(entry);
    DrawTextW(dis->hDC, wname.c_str(), -1, &name_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    if (is_triggering) {
        SelectObject(dis->hDC, font_mono_xs_.Get());
        SetTextColor(dis->hDC, palette_.accent_orange);
        RECT badge_rc{rc.right - Scale(78), rc.top, rc.right - Scale(8), rc.bottom};
        DrawTextW(dis->hDC, L"[RUNNING]", -1, &badge_rc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }

    SelectObject(dis->hDC, old_font);
}

void MainWindow::PopulateControlsFromConfig() {
    updating_ui_ = true;

    const std::wstring pct_str = std::to_wstring(config_.battery_pause_below_percent);
    SetWindowTextW(edit_battery_pct_, pct_str.c_str());
    EnableWindow(edit_battery_pct_, config_.allow_on_battery ? TRUE : FALSE);

    RefreshWhitelistBox();
    updating_ui_ = false;

    if (IsWindowVisible(hwnd_)) {
        RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
}

void MainWindow::RefreshWhitelistBox() {
    SendMessageW(list_whitelist_, LB_RESETCONTENT, 0, 0);
    for (const auto& entry : config_.game_whitelist) {
        const std::wstring w = Utf8ToWide(entry);
        SendMessageW(list_whitelist_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w.c_str()));
    }
}

void MainWindow::RestartPollTimer() {
    KillTimer(hwnd_, kPollTimerId);
    const UINT interval = static_cast<UINT>(std::clamp(config_.poll_interval_ms, 100, 2000));
    SetTimer(hwnd_, kPollTimerId, interval, nullptr);
}

void MainWindow::SyncGlobalHotkey() {
    if (hotkey_registered_) {
        UnregisterHotKey(hwnd_, kGlobalHotkeyId);
        hotkey_registered_ = false;
    }
    if (config_.enable_hotkey && hwnd_ != nullptr) {
        hotkey_registered_ = (RegisterHotKey(hwnd_, kGlobalHotkeyId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'K') != FALSE);
    }
}

void MainWindow::PersistConfig() {
    std::string err;
    if (!core::SaveConfig(config_path_, config_, &err)) {
        const std::wstring wmsg = L"Failed to save config.json:\n" + Utf8ToWide(err);
        MessageBoxW(hwnd_, wmsg.c_str(), L"KeepAlive - Save Error", MB_OK | MB_ICONERROR);
    } else {
        config_load_failed_on_boot_ = false;
    }
}

void MainWindow::ReloadConfigFromDisk() {
    core::Config loaded;
    std::string err;
    if (core::LoadOrCreateConfig(config_path_, loaded, nullptr, &err)) {
        config_ = std::move(loaded);
        config_load_failed_on_boot_ = false;
        worker_pool_.SetWorkloadMode(config_.workload_mode);
        SyncGlobalHotkey();
        PopulateControlsFromConfig();
        RestartPollTimer();
        EvaluateAndApplyPolicy();
    } else {
        const std::wstring wmsg = L"Failed to reload config.json (keeping active settings):\n\n" + Utf8ToWide(err);
        MessageBoxW(hwnd_, wmsg.c_str(), L"KeepAlive - Reload Error", MB_OK | MB_ICONWARNING);
    }
}

void MainWindow::OpenConfigInEditor() {
    if (!std::filesystem::exists(config_path_)) {
        PersistConfig();
    }
    const std::wstring wpath = config_path_.wstring();
    ShellExecuteW(hwnd_, L"open", wpath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void MainWindow::ShowAndFocusWindow() {
    startup_enabled_ = IsStartupShortcutEnabled();
    ShowWindow(hwnd_, SW_RESTORE);
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

void MainWindow::HideToTray() {
    ShowWindow(hwnd_, SW_HIDE);
}

void MainWindow::StartTimedPauseMinutes(int minutes) {
    manual_pause_ = false;
    timed_pause_active_ = true;
    timed_pause_until_ = std::chrono::steady_clock::now() + std::chrono::minutes(minutes);
    EvaluateAndApplyPolicy();
}

void MainWindow::CancelTimedPause() {
    timed_pause_active_ = false;
    EvaluateAndApplyPolicy();
}

int MainWindow::RemainingTimedPauseSeconds() const {
    if (!timed_pause_active_) {
        return 0;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now >= timed_pause_until_) {
        return 0;
    }
    const auto diff = std::chrono::duration_cast<std::chrono::seconds>(timed_pause_until_ - now).count();
    return static_cast<int>(std::max<long long>(1, diff));
}

void MainWindow::ShowTimedPauseButtonMenu() {
    UniqueMenu menu(CreatePopupMenu());
    if (!menu) {
        return;
    }
    AppendMenuW(menu.Get(), MF_STRING, kCmdTimedPause15, L"Pause 15 minutes");
    AppendMenuW(menu.Get(), MF_STRING, kCmdTimedPause30, L"Pause 30 minutes");
    AppendMenuW(menu.Get(), MF_STRING, kCmdTimedPause60, L"Pause 1 hour");
    if (timed_pause_active_) {
        AppendMenuW(menu.Get(), MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu.Get(), MF_STRING, kCmdCancelTimedPause, L"Cancel Timed Pause");
    }

    RECT btn_rc{};
    GetWindowRect(btn_timed_pause_, &btn_rc);
    TrackPopupMenu(menu.Get(), TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
                   btn_rc.left, btn_rc.bottom + 2, 0, hwnd_, nullptr);
}

void MainWindow::EvaluateAndApplyPolicy() {
    int rem_sec = RemainingTimedPauseSeconds();
    if (timed_pause_active_ && rem_sec <= 0) {
        timed_pause_active_ = false;
        rem_sec = 0;
    }

    core::PolicyInput input{};
    input.system_suspended = system_suspended_;
    input.manual_pause = manual_pause_;
    input.timed_pause_remaining_sec = rem_sec;
    input.power = power_monitor_.QueryPower();
    last_power_ = input.power;

    if (!system_suspended_ && !manual_pause_ && rem_sec == 0) {
        input.matched_game_exe = process_monitor_.FindRunningWhitelistedProcess(config_.game_whitelist);
        if (input.matched_game_exe.empty() && config_.auto_pause_on_fullscreen_d3d) {
            input.fullscreen_d3d_active = process_monitor_.IsFullscreenD3DActive();
        }
    }

    const core::PolicyDecision decision = core::EvaluatePolicy(config_, input);
    const bool state_changed = (decision != current_decision_);
    current_decision_ = decision;

    // Synchronize worker pool immediately (0 ms delay on game exit).
    worker_pool_.SetActive(decision.active);

    const std::string status_text = core::FormatStatusText(decision, worker_pool_.CoreCount());
    TrayVisualState visual = TrayVisualState::PausedAuto;
    if (decision.active) {
        visual = TrayVisualState::Active;
    } else if (decision.reason == core::PauseReason::Manual) {
        visual = TrayVisualState::PausedManual;
    } else if (decision.reason == core::PauseReason::TimedPause ||
               decision.reason == core::PauseReason::SystemSuspend) {
        visual = TrayVisualState::PausedTimed;
    }

    if (state_changed) {
        tray_.Update(visual, "KeepAlive - " + status_text);
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(tray_.GetIconHandle(visual)));
        SetWindowTextW(btn_toggle_pause_, (manual_pause_ || timed_pause_active_) ? L"RESUME" : L"PAUSE");
    }

    const std::string telemetry_sig =
        status_text + "|" +
        (last_power_.on_ac_power ? "AC" : ("DC" + std::to_string(last_power_.battery_percent))) + "|" +
        std::to_string(config_.poll_interval_ms) + "|" +
        std::to_string(config_.game_whitelist.size());

    if (telemetry_sig != last_telemetry_sig_) {
        last_telemetry_sig_ = telemetry_sig;
        if (IsWindowVisible(hwnd_)) {
            RECT mod1{Scale(10), Scale(10), Scale(474), Scale(158)};
            InvalidateRect(hwnd_, &mod1, FALSE);
            InvalidateRect(btn_toggle_pause_, nullptr, FALSE);
            InvalidateRect(list_whitelist_, nullptr, FALSE);
        }
    }
}

void MainWindow::OnPickRunningApp() {
    auto running = process_monitor_.ListRunningProcessesDetailed();
    if (running.empty()) {
        MessageBoxW(hwnd_, L"No user applications were found in the current process snapshot.", L"KeepAlive", MB_OK | MB_ICONINFORMATION);
        return;
    }

    const std::string chosen = ShowProcessPickerModal(
        instance_,
        hwnd_,
        palette_,
        font_mono_xs_.Get(),
        font_mono_sm_.Get(),
        font_sans_sm_.Get(),
        dpi_,
        std::move(running));
    if (!chosen.empty() && core::AddWhitelistEntry(config_, chosen)) {
        RefreshWhitelistBox();
        PersistConfig();
        EvaluateAndApplyPolicy();
        if (IsWindowVisible(hwnd_)) {
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

void MainWindow::OnBrowseExecutable() {
    wchar_t file_buf[1024] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Executables (*.exe)\0*.exe\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = 1024;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    ofn.lpstrTitle = L"Select Application to Auto-Pause KeepAlive";

    if (GetOpenFileNameW(&ofn)) {
        const std::string selected = WideToUtf8(file_buf);
        if (core::AddWhitelistEntry(config_, selected)) {
            RefreshWhitelistBox();
            PersistConfig();
            EvaluateAndApplyPolicy();
            if (IsWindowVisible(hwnd_)) {
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }
    }
}

void MainWindow::OnRemoveSelectedWhitelist() {
    const LRESULT sel = SendMessageW(list_whitelist_, LB_GETCURSEL, 0, 0);
    if (sel == LB_ERR || static_cast<size_t>(sel) >= config_.game_whitelist.size()) {
        return;
    }
    const std::string target = config_.game_whitelist[static_cast<size_t>(sel)];
    if (core::RemoveWhitelistEntry(config_, target)) {
        RefreshWhitelistBox();
        PersistConfig();
        EvaluateAndApplyPolicy();
        if (IsWindowVisible(hwnd_)) {
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

void MainWindow::OnBatteryThresholdChanged(bool commit_format) {
    if (updating_ui_) {
        return;
    }
    wchar_t buf[16] = {};
    GetWindowTextW(edit_battery_pct_, buf, 16);
    if (buf[0] == L'\0') {
        if (commit_format) {
            updating_ui_ = true;
            SetWindowTextW(edit_battery_pct_, std::to_wstring(config_.battery_pause_below_percent).c_str());
            updating_ui_ = false;
        }
        return;
    }
    const int raw_pct = _wtoi(buf);
    const int pct = std::clamp(raw_pct, 0, 100);
    if (commit_format && raw_pct != pct) {
        updating_ui_ = true;
        SetWindowTextW(edit_battery_pct_, std::to_wstring(pct).c_str());
        updating_ui_ = false;
    }
    if (pct != config_.battery_pause_below_percent) {
        config_.battery_pause_below_percent = pct;
        PersistConfig();
        EvaluateAndApplyPolicy();
    }
}

void MainWindow::OnToggleStartupShortcut() {
    const bool desired = !startup_enabled_;
    std::string err;
    if (SetStartupShortcutEnabled(desired, exe_path_, &err)) {
        startup_enabled_ = desired;
        InvalidateRect(chk_startup_, nullptr, FALSE);
    } else {
        const std::wstring wmsg = L"Unable to update Startup folder shortcut:\n" + Utf8ToWide(err);
        MessageBoxW(hwnd_, wmsg.c_str(), L"KeepAlive - Startup Shortcut", MB_OK | MB_ICONERROR);
    }
}

LRESULT CALLBACK MainWindow::WndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
        return TRUE;
    }
    if (self != nullptr) {
        return self->HandleMessage(msg, wparam, lparam);
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT MainWindow::HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == show_existing_msg_ && show_existing_msg_ != 0) {
        ShowAndFocusWindow();
        return 0;
    }
    if (msg == taskbar_created_msg_ && taskbar_created_msg_ != 0) {
        tray_.Recreate();
        return 0;
    }

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            PaintWindow(hdc);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            HDC hdc = reinterpret_cast<HDC>(wparam);
            HWND ctrl = reinterpret_cast<HWND>(lparam);
            const bool enabled = IsWindowEnabled(ctrl) != FALSE;
            SetTextColor(hdc, enabled ? palette_.ink_primary : palette_.ink_dim);
            SetBkColor(hdc, palette_.well_bg);
            return reinterpret_cast<LRESULT>(brush_well_.Get());
        }

        case WM_DRAWITEM: {
            const auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lparam);
            if (dis->CtlID == kCtrlListWhitelist) {
                DrawOwnerWhitelistItem(dis);
                return TRUE;
            }
            if (dis->CtlType == ODT_BUTTON) {
                DrawOwnerButton(dis);
                return TRUE;
            }
            break;
        }

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wparam);
            if (dpi_ < 96) {
                dpi_ = 96;
            }
            RecreateFonts();
            const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
            RECT rc = {0, 0, Scale(kClientLogicalW), Scale(kClientLogicalH)};
            AdjustWindowRectEx(&rc, style, FALSE, 0);
            const auto* suggested = reinterpret_cast<const RECT*>(lparam);
            SetWindowPos(
                hwnd_,
                nullptr,
                suggested->left,
                suggested->top,
                rc.right - rc.left,
                rc.bottom - rc.top,
                SWP_NOZORDER | SWP_NOACTIVATE);
            LayoutControls();
            RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
            return 0;
        }

        case WM_SETTINGCHANGE: {
            if (lparam != 0 && wcscmp(reinterpret_cast<LPCWSTR>(lparam), L"ImmersiveColorSet") == 0) {
                RefreshThemeResources();
                ApplyWindowChromeTheme();
                RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
            }
            return 0;
        }

        case WM_HOTKEY:
            if (wparam == kGlobalHotkeyId) {
                if (timed_pause_active_) {
                    timed_pause_active_ = false;
                    manual_pause_ = false;
                } else {
                    manual_pause_ = !manual_pause_;
                }
                EvaluateAndApplyPolicy();
                return 0;
            }
            break;

        case WM_TIMER:
            if (wparam == kPollTimerId) {
                EvaluateAndApplyPolicy();
                return 0;
            }
            break;

        case WM_POWERBROADCAST:
            if (wparam == PBT_APMSUSPEND) {
                system_suspended_ = true;
                EvaluateAndApplyPolicy();
                return TRUE;
            }
            if (wparam == PBT_APMRESUMEAUTOMATIC || wparam == PBT_APMRESUMESUSPEND) {
                system_suspended_ = false;
                EvaluateAndApplyPolicy();
                return TRUE;
            }
            if (wparam == PBT_APMPOWERSTATUSCHANGE) {
                EvaluateAndApplyPolicy();
                return TRUE;
            }
            break;

        case WM_QUERYENDSESSION:
            return TRUE;

        case WM_ENDSESSION:
            if (wparam != FALSE) {
                KillTimer(hwnd_, kPollTimerId);
                worker_pool_.Stop();
                tray_.Destroy();
            }
            return 0;

        case Win32TrayIcon::kTrayCallbackMsg:
            if (lparam == WM_LBUTTONUP || lparam == WM_LBUTTONDBLCLK) {
                ShowAndFocusWindow();
                return 0;
            }
            if (lparam == WM_RBUTTONUP || lparam == WM_CONTEXTMENU) {
                tray_.ShowContextMenu(
                    hwnd_,
                    core::FormatStatusText(current_decision_, worker_pool_.CoreCount()),
                    manual_pause_,
                    timed_pause_active_,
                    config_.auto_pause_on_fullscreen_d3d,
                    config_.allow_on_battery);
                return 0;
            }
            break;

        case WM_COMMAND: {
            const int id = LOWORD(wparam);
            const int code = HIWORD(wparam);
            switch (id) {
                case kCmdOpenSettings:
                    ShowAndFocusWindow();
                    return 0;

                case kCtrlTogglePause:
                case kCmdTogglePause:
                    if (timed_pause_active_) {
                        timed_pause_active_ = false;
                        manual_pause_ = false;
                    } else {
                        manual_pause_ = !manual_pause_;
                    }
                    EvaluateAndApplyPolicy();
                    return 0;

                case kCtrlTimedPause:
                    ShowTimedPauseButtonMenu();
                    return 0;

                case kCmdTimedPause15:
                    StartTimedPauseMinutes(15);
                    return 0;

                case kCmdTimedPause30:
                    StartTimedPauseMinutes(30);
                    return 0;

                case kCmdTimedPause60:
                    StartTimedPauseMinutes(60);
                    return 0;

                case kCmdCancelTimedPause:
                    CancelTimedPause();
                    return 0;

                case kCtrlHideTray:
                    HideToTray();
                    return 0;

                case kCtrlChkFullscreen:
                case kCmdToggleFullscreen:
                    config_.auto_pause_on_fullscreen_d3d = !config_.auto_pause_on_fullscreen_d3d;
                    PersistConfig();
                    EvaluateAndApplyPolicy();
                    InvalidateRect(chk_fullscreen_, nullptr, FALSE);
                    return 0;

                case kCtrlChkBattery:
                case kCmdToggleBattery:
                    config_.allow_on_battery = !config_.allow_on_battery;
                    EnableWindow(edit_battery_pct_, config_.allow_on_battery ? TRUE : FALSE);
                    PersistConfig();
                    EvaluateAndApplyPolicy();
                    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
                    return 0;

                case kCtrlEditBatteryPct:
                    if (code == EN_CHANGE) {
                        OnBatteryThresholdChanged(false);
                    } else if (code == EN_KILLFOCUS) {
                        OnBatteryThresholdChanged(true);
                    }
                    return 0;

                case kCtrlChkStartMin:
                    config_.start_minimized = !config_.start_minimized;
                    PersistConfig();
                    InvalidateRect(chk_start_min_, nullptr, FALSE);
                    return 0;

                case kCtrlChkStartup:
                    OnToggleStartupShortcut();
                    return 0;

                case kCtrlChkHotkey:
                    config_.enable_hotkey = !config_.enable_hotkey;
                    SyncGlobalHotkey();
                    if (config_.enable_hotkey && !hotkey_registered_) {
                        config_.enable_hotkey = false;
                        MessageBoxW(
                            hwnd_,
                            L"Ctrl+Alt+K is already registered by another application.",
                            L"KeepAlive - Hotkey Unavailable",
                            MB_OK | MB_ICONWARNING);
                    } else {
                        PersistConfig();
                    }
                    InvalidateRect(chk_hotkey_, nullptr, FALSE);
                    return 0;

                case kCtrlModeContinuous:
                    if (config_.workload_mode != core::WorkloadMode::Continuous) {
                        config_.workload_mode = core::WorkloadMode::Continuous;
                        worker_pool_.SetWorkloadMode(config_.workload_mode);
                        PersistConfig();
                        EvaluateAndApplyPolicy();
                        InvalidateRect(btn_mode_continuous_, nullptr, FALSE);
                        InvalidateRect(btn_mode_pulsed_, nullptr, FALSE);
                    }
                    return 0;

                case kCtrlModePulsed:
                    if (config_.workload_mode != core::WorkloadMode::Pulsed) {
                        config_.workload_mode = core::WorkloadMode::Pulsed;
                        worker_pool_.SetWorkloadMode(config_.workload_mode);
                        PersistConfig();
                        EvaluateAndApplyPolicy();
                        InvalidateRect(btn_mode_continuous_, nullptr, FALSE);
                        InvalidateRect(btn_mode_pulsed_, nullptr, FALSE);
                    }
                    return 0;

                case kCtrlBtnPickRunning:
                    OnPickRunningApp();
                    return 0;

                case kCtrlBtnBrowseExe:
                    OnBrowseExecutable();
                    return 0;

                case kCtrlBtnRemoveExe:
                    OnRemoveSelectedWhitelist();
                    return 0;

                case kCtrlBtnOpenConfig:
                case kCmdOpenConfig:
                    OpenConfigInEditor();
                    return 0;

                case kCtrlBtnReloadConfig:
                case kCmdReloadConfig:
                    ReloadConfigFromDisk();
                    return 0;

                case kCtrlBtnExit:
                case kCmdExit:
                    exiting_ = true;
                    DestroyWindow(hwnd_);
                    return 0;

                default:
                    break;
            }
            break;
        }

        case WM_SIZE:
            if (wparam == SIZE_MINIMIZED) {
                HideToTray();
                return 0;
            }
            break;

        case WM_CLOSE:
            if (!exiting_) {
                HideToTray();
                return 0;
            }
            break;

        case WM_DESTROY:
            KillTimer(hwnd_, kPollTimerId);
            if (hotkey_registered_) {
                UnregisterHotKey(hwnd_, kGlobalHotkeyId);
                hotkey_registered_ = false;
            }
            tray_.Destroy();
            worker_pool_.Stop();
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }

    return DefWindowProcW(hwnd_, msg, wparam, lparam);
}

} // namespace keepalive::platform::win32
