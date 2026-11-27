#include "platform/win32/main_window.hpp"

#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>

#include <algorithm>
#include <vector>

namespace keepalive::platform::win32 {

namespace {

constexpr wchar_t kMainWindowClass[] = L"KeepAliveMainWindowClass";
constexpr wchar_t kPickerWindowClass[] = L"KeepAliveProcessPickerClass";
constexpr UINT_PTR kPollTimerId = 1;
constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;

enum ControlId : int {
    kCtrlTogglePause = 1001,
    kCtrlHideTray = 1002,
    kCtrlChkFullscreen = 1003,
    kCtrlChkBattery = 1004,
    kCtrlEditBatteryPct = 1005,
    kCtrlChkStartMin = 1006,
    kCtrlComboMode = 1007,
    kCtrlListWhitelist = 1008,
    kCtrlBtnPickRunning = 1009,
    kCtrlBtnBrowseExe = 1010,
    kCtrlBtnRemoveExe = 1011,
    kCtrlBtnOpenConfig = 1012,
    kCtrlBtnReloadConfig = 1013,
    kCtrlBtnExit = 1014,

    kPickerList = 3001,
    kPickerBtnAdd = 3002,
    kPickerBtnCancel = 3003
};

UINT QueryWindowDpi(HWND hwnd) {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 != nullptr) {
        auto fn = reinterpret_cast<GetDpiForWindowFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")));
        if (fn != nullptr) {
            UINT d = fn(hwnd);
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

struct ProcessPickerState {
    std::vector<std::string> processes;
    std::string chosen_exe;
    bool accepted = false;
    bool done = false;
    HWND list_hwnd = nullptr;
    HFONT font = nullptr;
    UINT dpi = 96;
};

int ScaleDpi(int px, UINT dpi) {
    return MulDiv(px, static_cast<int>(dpi), 96);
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
        if (sel != LB_ERR && static_cast<size_t>(sel) < st->processes.size()) {
            st->chosen_exe = st->processes[static_cast<size_t>(sel)];
            st->accepted = true;
            st->done = true;
            DestroyWindow(hwnd);
        }
    };

    switch (msg) {
        case WM_CREATE: {
            const int m = ScaleDpi(12, st->dpi);
            HWND lbl = CreateWindowExW(
                0, L"STATIC", L"Select a currently running app to pause KeepAlive automatically:",
                WS_CHILD | WS_VISIBLE,
                m, m, ScaleDpi(320, st->dpi), ScaleDpi(20, st->dpi),
                hwnd, nullptr, nullptr, nullptr);
            SendMessageW(lbl, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            st->list_hwnd = CreateWindowExW(
                WS_EX_CLIENTEDGE, L"LISTBOX", nullptr,
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                m, ScaleDpi(36, st->dpi), ScaleDpi(326, st->dpi), ScaleDpi(240, st->dpi),
                hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPickerList)), nullptr, nullptr);
            SendMessageW(st->list_hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            for (const auto& proc : st->processes) {
                const std::wstring wproc = Utf8ToWide(proc);
                SendMessageW(st->list_hwnd, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wproc.c_str()));
            }
            if (!st->processes.empty()) {
                SendMessageW(st->list_hwnd, LB_SETCURSEL, 0, 0);
            }

            HWND btn_add = CreateWindowExW(
                0, L"BUTTON", L"Add Selected",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                ScaleDpi(156, st->dpi), ScaleDpi(288, st->dpi), ScaleDpi(100, st->dpi), ScaleDpi(28, st->dpi),
                hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPickerBtnAdd)), nullptr, nullptr);
            SendMessageW(btn_add, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            HWND btn_cancel = CreateWindowExW(
                0, L"BUTTON", L"Cancel",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                ScaleDpi(262, st->dpi), ScaleDpi(288, st->dpi), ScaleDpi(76, st->dpi), ScaleDpi(28, st->dpi),
                hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPickerBtnCancel)), nullptr, nullptr);
            SendMessageW(btn_cancel, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);
            return 0;
        }
        case WM_COMMAND: {
            const int id = LOWORD(wparam);
            const int code = HIWORD(wparam);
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
    HFONT font,
    UINT dpi,
    std::vector<std::string> running_processes) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &PickerWndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = kPickerWindowClass;
    RegisterClassExW(&wc);

    ProcessPickerState state;
    state.processes = std::move(running_processes);
    state.font = font;
    state.dpi = dpi;

    RECT rc = {0, 0, ScaleDpi(350, dpi), ScaleDpi(328, dpi)};
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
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
        L"Pick Running Application",
        style,
        x, y, width, height,
        parent,
        nullptr,
        instance,
        &state);

    if (dlg == nullptr) {
        return {};
    }

    if (IsSystemDarkModeEnabled()) {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(dlg, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark));
    }

    EnableWindow(parent, FALSE);
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);

    MSG msg{};
    while (!state.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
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
    std::filesystem::path config_path,
    core::Config initial_config,
    IWorkerPool& worker_pool,
    IPowerMonitor& power_monitor,
    IProcessMonitor& process_monitor)
    : instance_(instance),
      show_existing_msg_(show_existing_msg),
      config_path_(std::move(config_path)),
      config_(std::move(initial_config)),
      worker_pool_(worker_pool),
      power_monitor_(power_monitor),
      process_monitor_(process_monitor) {}

MainWindow::~MainWindow() {
    tray_.Destroy();
}

int MainWindow::Scale(int logical_px) const {
    return MulDiv(logical_px, static_cast<int>(dpi_), 96);
}

bool MainWindow::Create(bool start_minimized) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &MainWindow::WndProc;
    wc.hInstance = instance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = kMainWindowClass;
    RegisterClassExW(&wc);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    // Create top-level window (never HWND_MESSAGE) so WM_POWERBROADCAST is received even when hidden.
    hwnd_ = CreateWindowExW(
        0,
        kMainWindowClass,
        L"KeepAlive",
        style,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        470,
        520,
        nullptr,
        nullptr,
        instance_,
        this);

    if (hwnd_ == nullptr) {
        return false;
    }

    dpi_ = QueryWindowDpi(hwnd_);

    RECT rc = {0, 0, Scale(448), Scale(498)};
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    const int win_w = rc.right - rc.left;
    const int win_h = rc.bottom - rc.top;
    const int screen_w = GetSystemMetrics(SM_CXSCREEN);
    const int screen_h = GetSystemMetrics(SM_CYSCREEN);
    SetWindowPos(
        hwnd_,
        nullptr,
        (screen_w - win_w) / 2,
        (screen_h - win_h) / 2,
        win_w,
        win_h,
        SWP_NOZORDER);

    ApplySystemTitleBarTheme();
    CreateChildControls();
    PopulateControlsFromConfig();

    tray_.Create(hwnd_);
    SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(tray_.GetIconHandle(TrayVisualState::Active)));
    SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(tray_.GetIconHandle(TrayVisualState::Active)));

    worker_pool_.SetWorkloadMode(config_.workload_mode);
    EvaluateAndApplyPolicy();
    RestartPollTimer();

    if (start_minimized) {
        ShowWindow(hwnd_, SW_HIDE);
    } else {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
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

void MainWindow::ApplySystemTitleBarTheme() {
    BOOL dark = IsSystemDarkModeEnabled() ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark));
}

void MainWindow::CreateChildControls() {
    font_regular_.Reset(CreateFontW(
        -Scale(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI"));

    font_bold_.Reset(CreateFontW(
        -Scale(18), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI"));

    font_small_.Reset(CreateFontW(
        -Scale(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI"));

    auto set_font = [](HWND ctrl, HFONT font) {
        SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    };

    const int pad = Scale(16);
    const int content_w = Scale(416);

    // Section 1: Live Status Header
    lbl_status_ = CreateWindowExW(
        0, L"STATIC", L"Initializing...",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        pad, Scale(14), content_w, Scale(26),
        hwnd_, nullptr, instance_, nullptr);
    set_font(lbl_status_, font_bold_.Get());

    lbl_substatus_ = CreateWindowExW(
        0, L"STATIC", L"Power: AC Online | Workload: Continuous",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        pad, Scale(42), content_w, Scale(18),
        hwnd_, nullptr, instance_, nullptr);
    set_font(lbl_substatus_, font_small_.Get());

    btn_toggle_pause_ = CreateWindowExW(
        0, L"BUTTON", L"Pause KeepAlive",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
        pad, Scale(68), Scale(200), Scale(30),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlTogglePause)), instance_, nullptr);
    set_font(btn_toggle_pause_, font_regular_.Get());

    btn_hide_tray_ = CreateWindowExW(
        0, L"BUTTON", L"Minimize to Tray",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        pad + Scale(212), Scale(68), Scale(204), Scale(30),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlHideTray)), instance_, nullptr);
    set_font(btn_hide_tray_, font_regular_.Get());

    // Section 2: Behavior Settings Group
    HWND grp_behavior = CreateWindowExW(
        0, L"BUTTON", L"Behavior",
        WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
        pad, Scale(110), content_w, Scale(138),
        hwnd_, nullptr, instance_, nullptr);
    set_font(grp_behavior, font_regular_.Get());

    chk_fullscreen_ = CreateWindowExW(
        0, L"BUTTON", L"Auto-pause on fullscreen Direct3D games",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        pad + Scale(12), Scale(132), Scale(380), Scale(22),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlChkFullscreen)), instance_, nullptr);
    set_font(chk_fullscreen_, font_regular_.Get());

    chk_battery_ = CreateWindowExW(
        0, L"BUTTON", L"Allow on battery (DC)",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        pad + Scale(12), Scale(158), Scale(190), Scale(22),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlChkBattery)), instance_, nullptr);
    set_font(chk_battery_, font_regular_.Get());

    HWND lbl_pct = CreateWindowExW(
        0, L"STATIC", L"Pause below (%):",
        WS_CHILD | WS_VISIBLE | SS_RIGHT,
        pad + Scale(216), Scale(161), Scale(126), Scale(20),
        hwnd_, nullptr, instance_, nullptr);
    set_font(lbl_pct, font_regular_.Get());

    edit_battery_pct_ = CreateWindowExW(
        WS_EX_CLIENTEDGE, L"EDIT", L"25",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_RIGHT,
        pad + Scale(348), Scale(158), Scale(54), Scale(22),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlEditBatteryPct)), instance_, nullptr);
    set_font(edit_battery_pct_, font_regular_.Get());

    chk_start_min_ = CreateWindowExW(
        0, L"BUTTON", L"Start minimized to tray on launch",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
        pad + Scale(12), Scale(184), Scale(380), Scale(22),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlChkStartMin)), instance_, nullptr);
    set_font(chk_start_min_, font_regular_.Get());

    HWND lbl_mode = CreateWindowExW(
        0, L"STATIC", L"Workload mode:",
        WS_CHILD | WS_VISIBLE,
        pad + Scale(12), Scale(214), Scale(120), Scale(20),
        hwnd_, nullptr, instance_, nullptr);
    set_font(lbl_mode, font_regular_.Get());

    combo_mode_ = CreateWindowExW(
        0, L"COMBOBOX", nullptr,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
        pad + Scale(138), Scale(210), Scale(264), Scale(120),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlComboMode)), instance_, nullptr);
    set_font(combo_mode_, font_regular_.Get());
    SendMessageW(combo_mode_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Continuous (Deterministic C6 = 0%)"));
    SendMessageW(combo_mode_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Pulsed (Experimental lower power)"));

    // Section 3: App Pause Whitelist Group
    HWND grp_whitelist = CreateWindowExW(
        0, L"BUTTON", L"Pause Automatically When These Apps Run",
        WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
        pad, Scale(258), content_w, Scale(188),
        hwnd_, nullptr, instance_, nullptr);
    set_font(grp_whitelist, font_regular_.Get());

    list_whitelist_ = CreateWindowExW(
        WS_EX_CLIENTEDGE, L"LISTBOX", nullptr,
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
        pad + Scale(12), Scale(282), Scale(392), Scale(116),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlListWhitelist)), instance_, nullptr);
    set_font(list_whitelist_, font_regular_.Get());

    btn_pick_running_ = CreateWindowExW(
        0, L"BUTTON", L"Pick Running App...",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        pad + Scale(12), Scale(406), Scale(144), Scale(28),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlBtnPickRunning)), instance_, nullptr);
    set_font(btn_pick_running_, font_regular_.Get());

    btn_browse_exe_ = CreateWindowExW(
        0, L"BUTTON", L"Browse .exe...",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        pad + Scale(164), Scale(406), Scale(118), Scale(28),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlBtnBrowseExe)), instance_, nullptr);
    set_font(btn_browse_exe_, font_regular_.Get());

    btn_remove_exe_ = CreateWindowExW(
        0, L"BUTTON", L"Remove",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        pad + Scale(290), Scale(406), Scale(114), Scale(28),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlBtnRemoveExe)), instance_, nullptr);
    set_font(btn_remove_exe_, font_regular_.Get());

    // Bottom footer actions
    btn_open_config_ = CreateWindowExW(
        0, L"BUTTON", L"Open config.json",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        pad, Scale(456), Scale(130), Scale(28),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlBtnOpenConfig)), instance_, nullptr);
    set_font(btn_open_config_, font_regular_.Get());

    btn_reload_config_ = CreateWindowExW(
        0, L"BUTTON", L"Reload Config",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        pad + Scale(138), Scale(456), Scale(110), Scale(28),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlBtnReloadConfig)), instance_, nullptr);
    set_font(btn_reload_config_, font_regular_.Get());

    btn_exit_ = CreateWindowExW(
        0, L"BUTTON", L"Exit",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        pad + content_w - Scale(88), Scale(456), Scale(88), Scale(28),
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlBtnExit)), instance_, nullptr);
    set_font(btn_exit_, font_regular_.Get());
}

void MainWindow::PopulateControlsFromConfig() {
    updating_ui_ = true;

    SendMessageW(chk_fullscreen_, BM_SETCHECK, config_.auto_pause_on_fullscreen_d3d ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chk_battery_, BM_SETCHECK, config_.allow_on_battery ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chk_start_min_, BM_SETCHECK, config_.start_minimized ? BST_CHECKED : BST_UNCHECKED, 0);

    const std::wstring pct_str = std::to_wstring(config_.battery_pause_below_percent);
    SetWindowTextW(edit_battery_pct_, pct_str.c_str());
    EnableWindow(edit_battery_pct_, config_.allow_on_battery ? TRUE : FALSE);

    const int mode_idx = (config_.workload_mode == core::WorkloadMode::Pulsed) ? 1 : 0;
    SendMessageW(combo_mode_, CB_SETCURSEL, static_cast<WPARAM>(mode_idx), 0);

    RefreshWhitelistBox();
    updating_ui_ = false;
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

void MainWindow::PersistConfig() {
    core::SaveConfig(config_path_, config_, nullptr);
}

void MainWindow::ReloadConfigFromDisk() {
    core::Config loaded;
    if (core::LoadOrCreateConfig(config_path_, loaded, nullptr, nullptr)) {
        config_ = std::move(loaded);
        worker_pool_.SetWorkloadMode(config_.workload_mode);
        PopulateControlsFromConfig();
        RestartPollTimer();
        EvaluateAndApplyPolicy();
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
    ShowWindow(hwnd_, SW_RESTORE);
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
}

void MainWindow::HideToTray() {
    ShowWindow(hwnd_, SW_HIDE);
}

void MainWindow::EvaluateAndApplyPolicy() {
    core::PolicyInput input{};
    input.manual_pause = manual_pause_;
    input.power = power_monitor_.QueryPower();
    last_power_ = input.power;

    if (!manual_pause_) {
        input.matched_game_exe = process_monitor_.FindRunningWhitelistedProcess(config_.game_whitelist);
        if (input.matched_game_exe.empty() && config_.auto_pause_on_fullscreen_d3d) {
            input.fullscreen_d3d_active = process_monitor_.IsFullscreenD3DActive();
        }
    }

    const core::PolicyDecision decision = core::EvaluatePolicy(config_, input);
    const bool state_changed = (decision != current_decision_);
    current_decision_ = decision;

    // Always synchronize worker pool immediately (0 ms delay on game exit).
    worker_pool_.SetActive(decision.active);

    const std::string status_text = core::FormatStatusText(decision, worker_pool_.CoreCount());
    const TrayVisualState visual = decision.active
        ? TrayVisualState::Active
        : (decision.reason == core::PauseReason::Manual
            ? TrayVisualState::PausedManual
            : TrayVisualState::PausedAuto);

    if (state_changed || GetWindowTextLengthW(lbl_status_) == 0) {
        tray_.Update(visual, "KeepAlive - " + status_text);
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(tray_.GetIconHandle(visual)));
        SetWindowTextW(lbl_status_, Utf8ToWide(status_text).c_str());
        SetWindowTextW(btn_toggle_pause_, manual_pause_ ? L"Resume KeepAlive" : L"Pause KeepAlive");
    }

    const std::string power_str = last_power_.on_ac_power
        ? "AC Online"
        : ("Battery " + std::to_string(last_power_.battery_percent) + "%");
    const std::string mode_str = (config_.workload_mode == core::WorkloadMode::Pulsed)
        ? "Pulsed"
        : "Continuous";
    const std::string sub = "Power: " + power_str + "  |  Mode: " + mode_str +
                            "  |  Whitelist: " + std::to_string(config_.game_whitelist.size()) + " apps";
    SetWindowTextW(lbl_substatus_, Utf8ToWide(sub).c_str());
}

void MainWindow::OnPickRunningApp() {
    auto running = process_monitor_.ListRunningProcesses();
    if (running.empty()) {
        MessageBoxW(hwnd_, L"No user applications were found in the current process snapshot.", L"KeepAlive", MB_OK | MB_ICONINFORMATION);
        return;
    }

    const std::string chosen = ShowProcessPickerModal(
        instance_, hwnd_, font_regular_.Get(), dpi_, std::move(running));
    if (!chosen.empty() && core::AddWhitelistEntry(config_, chosen)) {
        RefreshWhitelistBox();
        PersistConfig();
        EvaluateAndApplyPolicy();
    }
}

void MainWindow::OnBrowseExecutable() {
    wchar_t file_buf[MAX_PATH] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Executables (*.exe)\0*.exe\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    ofn.lpstrTitle = L"Select Application to Auto-Pause KeepAlive";

    if (GetOpenFileNameW(&ofn)) {
        const std::string selected = WideToUtf8(file_buf);
        if (core::AddWhitelistEntry(config_, selected)) {
            RefreshWhitelistBox();
            PersistConfig();
            EvaluateAndApplyPolicy();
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
    }
}

void MainWindow::OnBatteryThresholdChanged() {
    if (updating_ui_) {
        return;
    }
    wchar_t buf[16] = {};
    GetWindowTextW(edit_battery_pct_, buf, 16);
    if (buf[0] == L'\0') {
        return;
    }
    const int pct = std::clamp(_wtoi(buf), 0, 100);
    if (pct != config_.battery_pause_below_percent) {
        config_.battery_pause_below_percent = pct;
        PersistConfig();
        EvaluateAndApplyPolicy();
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

    switch (msg) {
        case WM_TIMER:
            if (wparam == kPollTimerId) {
                EvaluateAndApplyPolicy();
                return 0;
            }
            break;

        case WM_POWERBROADCAST:
            if (wparam == PBT_APMPOWERSTATUSCHANGE || wparam == PBT_APMRESUMEAUTOMATIC) {
                EvaluateAndApplyPolicy();
                return TRUE;
            }
            break;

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
                    manual_pause_ = !manual_pause_;
                    EvaluateAndApplyPolicy();
                    return 0;

                case kCtrlHideTray:
                    HideToTray();
                    return 0;

                case kCtrlChkFullscreen:
                    if (!updating_ui_) {
                        config_.auto_pause_on_fullscreen_d3d =
                            (SendMessageW(chk_fullscreen_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                        PersistConfig();
                        EvaluateAndApplyPolicy();
                    }
                    return 0;

                case kCmdToggleFullscreen:
                    config_.auto_pause_on_fullscreen_d3d = !config_.auto_pause_on_fullscreen_d3d;
                    PopulateControlsFromConfig();
                    PersistConfig();
                    EvaluateAndApplyPolicy();
                    return 0;

                case kCtrlChkBattery:
                    if (!updating_ui_) {
                        config_.allow_on_battery =
                            (SendMessageW(chk_battery_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                        EnableWindow(edit_battery_pct_, config_.allow_on_battery ? TRUE : FALSE);
                        PersistConfig();
                        EvaluateAndApplyPolicy();
                    }
                    return 0;

                case kCmdToggleBattery:
                    config_.allow_on_battery = !config_.allow_on_battery;
                    PopulateControlsFromConfig();
                    PersistConfig();
                    EvaluateAndApplyPolicy();
                    return 0;

                case kCtrlEditBatteryPct:
                    if (code == EN_CHANGE) {
                        OnBatteryThresholdChanged();
                    }
                    return 0;

                case kCtrlChkStartMin:
                    if (!updating_ui_) {
                        config_.start_minimized =
                            (SendMessageW(chk_start_min_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                        PersistConfig();
                    }
                    return 0;

                case kCtrlComboMode:
                    if (!updating_ui_ && code == CBN_SELCHANGE) {
                        const LRESULT idx = SendMessageW(combo_mode_, CB_GETCURSEL, 0, 0);
                        config_.workload_mode = (idx == 1)
                            ? core::WorkloadMode::Pulsed
                            : core::WorkloadMode::Continuous;
                        worker_pool_.SetWorkloadMode(config_.workload_mode);
                        PersistConfig();
                        EvaluateAndApplyPolicy();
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
