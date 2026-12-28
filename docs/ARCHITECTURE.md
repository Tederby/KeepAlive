# Architecture

KeepAlive is structured into an OS-agnostic C++20 core (`src/core/`) and a platform abstraction layer (`src/platform/`) supporting native Windows 11 (`src/platform/win32/`) and Linux (`src/platform/linux/`) backends without duplicating policy logic.

## High-Level Layers

```text
+-----------------------------------------------------------------------+
|  Entrypoints: src/main_win32.cpp (GUI/Tray) | src/main_linux.cpp (CLI)|
+-----------------------------------+-----------------------------------+
                                    |
        +---------------------------+---------------------------+
        |                                                       |
        v                                                       v
+-------------------------------+       +-------------------------------+
|  src/core/ (OS-Agnostic)      |       |  src/platform/{win32,linux}/  |
|  - Config (portable JSON)     |       |  - WorkerPool (affinity/idle) |
|  - StateMachine (policy)      |       |  - PowerMonitor (AC/Battery)  |
|  - Workload (scalar int ALU)  |       |  - ProcessMonitor (whitelist) |
|    * zero OS headers          |       |  - Win32 Tray/UI (Windows)    |
+-------------------------------+       +-------------------------------+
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

- **Thread Topology:** `Win32WorkerPool` queries `GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)` and pins thread `i` with `SetThreadAffinityMask(thread, 1ULL << i)`. `LinuxWorkerPool` inspects available CPUs via `sched_getaffinity` (fallback `sysconf(_SC_NPROCESSORS_ONLN)`) and pins each worker with `pthread_setaffinity_np`.
- **Scheduling Priority:** On Windows, process priority is set to `BELOW_NORMAL_PRIORITY_CLASS` while every worker thread runs at `THREAD_PRIORITY_IDLE`. On Linux, each worker thread runs under `SCHED_IDLE` (fallback `nice(19)`) so interactive desktop, audio, and game workloads always preempt keepalive threads.
- **Workload Isolation:** `src/core/workload.cpp` executes scalar register-bound xorshift64 / `PAUSE` loops with compiler barriers and is compiled with `-mno-avx -mno-avx2 -mno-fma` on x86/x86_64. It supports `continuous` (default), `relax`, and `pulsed` modes.
  - `relax` keeps every logical core strictly in `100% C0` (`0%` `C1`/`C2`/`C3`, zero OS sleep, zero timer interrupts) using `PAUSE`-dominated batches (`4096` `pause` hints per scalar step) to minimize dynamic ALU switching power when CPU boost is capped or disabled on shared-PPT APUs.
  - On **Linux**, `pulsed` (experimental) pairs short scalar batches with sub-residency `clock_nanosleep` pacing (`DetectRecommendedC1PaceUs()`, auto-computed from `/sys/devices/system/cpu/cpu0/cpuidle/`) so cores rest in shallow `C1` while blocking deep `C2`/`C3` (`CC6`).
  - On **Windows**, `pulsed` currently uses `_mm_pause()` micro-yields without OS sleep; implementing and verifying a Windows high-resolution timer C1-only pacing path is deferred to native Windows 11 testing (see `docs/CONFIGURATION.md`).
- **Zero-CPU Pause:** When paused, workers exit the active loop and block on an OS wait primitive (`WaitForMultipleObjects` on Windows, `std::condition_variable` on Linux), reducing CPU usage strictly to `0.0%`.

## Native Industrial UI and Tray Lifecycle

- **Top-Level Hidden Window:** `MainWindow` is a standard top-level Win32 window (never `HWND_MESSAGE`) so it receives `WM_POWERBROADCAST`, `WM_ENDSESSION`, `WM_HOTKEY`, and `TaskbarCreated` even while hidden in the tray.
- **Minimize/Close to Tray and Recovery:** Minimizing or clicking Close hides the window (`SW_HIDE`) while the tray service continues running. If `explorer.exe` restarts, handling `TaskbarCreated` recreates the tray icon automatically.
- **Zero GPU Context:** The UI uses 100% native Win32 double-buffered GDI painting, custom owner-draw controls, Per-Monitor V2 `WM_DPICHANGED` layout rescaling, and live `WM_SETTINGCHANGE` Light/Dark theme switching with `DwmSetWindowAttribute` chrome styling -- zero WebView2, zero Direct3D/OpenGL context, and zero repaint loop when hidden.
- **Opt-In Startup Shortcut:** `src/platform/win32/startup_shortcut.*` manages `%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup\KeepAlive.lnk` strictly on explicit user toggle without modifying the Windows Registry.
