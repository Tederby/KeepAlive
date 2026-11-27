# Architecture

KeepAlive is structured into an OS-agnostic C++20 core (`src/core/`) and a platform abstraction layer (`src/platform/`) so Windows 11 is supported natively today while enabling future porting to Linux without rewriting policy logic.

## High-Level Layers

```text
+-----------------------------------------------------------------------+
|  src/main_win32.cpp (Application Wiring & Single-Instance Mutex)      |
+-----------------------------------+-----------------------------------+
                                    |
        +---------------------------+---------------------------+
        |                                                       |
        v                                                       v
+-------------------------------+       +-------------------------------+
|  src/core/ (OS-Agnostic)      |       |  src/platform/win32/          |
|  - Config (portable JSON)     |       |  - Win32WorkerPool            |
|  - StateMachine (policy)      |       |  - Win32PowerMonitor          |
|  - Workload (scalar int ALU)  |       |  - Win32ProcessMonitor        |
|    * zero <windows.h>         |       |  - Win32TrayIcon              |
+-------------------------------+       |  - MainWindow (minimalist UI) |
                                        +-------------------------------+
```

## Deterministic Policy State Machine (`src/core/state_machine.*`)

On every poll tick, power broadcast, hotkey toggle, or user action, `EvaluatePolicy()` resolves the desired worker state using a strict priority order:

1. `SystemSuspend` -- Windows broadcast `PBT_APMSUSPEND`; workers pause before sleep and re-evaluate on `PBT_APMRESUMEAUTOMATIC`.
2. `Manual` -- User explicitly paused KeepAlive.
3. `TimedPause` -- User activated a timed pause (`15m`, `30m`, or `1h`) with remaining countdown seconds > 0.
4. `GameWhitelist` -- A process name matching the case-insensitive whitelist in `config.json` is currently running.
5. `FullscreenD3D` -- `auto_pause_on_fullscreen_d3d` is enabled and Windows reports `QUNS_RUNNING_D3D_FULL_SCREEN`.
6. `BatteryDC` / `BatteryLow` -- System is running on DC battery and either `allow_on_battery` is `false`, or battery percentage is below `battery_pause_below_percent`.
7. `Active` -- Workers run on all logical cores.

Transitions from `GameWhitelist` back to `Active` execute immediately (`0 ms` artificial delay) once the whitelisted process disappears from the process snapshot.

## Worker Pool and Keepalive Workload

- **Thread Topology:** `Win32WorkerPool` queries `GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)` and spawns one OS thread per logical core, pinning thread `i` with `SetThreadAffinityMask(thread, 1ULL << i)`.
- **Scheduling Priority:** Process priority is set to `BELOW_NORMAL_PRIORITY_CLASS` so the UI, poll timer, and hotkeys stay responsive under heavy CPU load, while every worker thread runs at `THREAD_PRIORITY_IDLE` so interactive and background workloads always preempt keepalive threads.
- **Workload Isolation:** `src/core/workload.cpp` executes a scalar register-bound xorshift64 loop with a compiler barrier and is compiled with `-mno-avx -mno-avx2 -mno-fma`. It supports `continuous` (default) and `pulsed` (`_mm_pause()` micro-yield) modes.
- **Zero-CPU Pause:** When paused, workers exit the tight loop and block on a Win32 manual-reset event (`WaitForMultipleObjects`), reducing CPU usage to `0.0%`.

## Native Industrial UI and Tray Lifecycle

- **Top-Level Hidden Window:** `MainWindow` is a standard top-level Win32 window (never `HWND_MESSAGE`) so it receives `WM_POWERBROADCAST`, `WM_ENDSESSION`, `WM_HOTKEY`, and `TaskbarCreated` even while hidden in the tray.
- **Minimize/Close to Tray and Recovery:** Minimizing or clicking Close hides the window (`SW_HIDE`) while the tray service continues running. If `explorer.exe` restarts, handling `TaskbarCreated` recreates the tray icon automatically.
- **Zero GPU Context:** The UI uses 100% native Win32 double-buffered GDI painting, custom owner-draw controls, Per-Monitor V2 `WM_DPICHANGED` layout rescaling, and live `WM_SETTINGCHANGE` Light/Dark theme switching with `DwmSetWindowAttribute` chrome styling -- zero WebView2, zero Direct3D/OpenGL context, and zero repaint loop when hidden.
- **Opt-In Startup Shortcut:** `src/platform/win32/startup_shortcut.*` manages `%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup\KeepAlive.lnk` strictly on explicit user toggle without modifying the Windows Registry.
