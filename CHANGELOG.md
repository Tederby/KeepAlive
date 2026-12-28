# Changelog

All notable changes to KeepAlive are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and Semantic Versioning.

## [Unreleased]

### Added
- `relax` workload mode (`WorkloadMode::Relax`, `--mode relax` on Linux and `"workload_mode": "relax"` in `config.json`) implementing a `PAUSE`-dominated `100% C0` loop (`0%` `C1`/`C2`/`C3`, zero OS sleep, zero timer/HPET wakeups) to minimize dynamic CPU power draw and preserve APU iGPU headroom when CPU boost is capped or disabled.

### Changed
- Set Linux `resources/keepalive.service`, `README.md`, and `docs/` usage defaults back to `continuous` mode (`100% C0`) for maximum Zen 2 stability, documenting Linux `pulsed` C1-only pacing as an optional experimental mode.

## [0.3.0] - 2026-12-25

### Added
- Native Linux headless CLI/daemon backend (`src/platform/linux/` and `src/main_linux.cpp`) implementing `IWorkerPool` (`pthread_setaffinity_np`, `SCHED_IDLE`, `std::condition_variable` zero-CPU pause), `IPowerMonitor` (`/sys/class/power_supply/*` scanning `Mains` and system `Battery` devices), and `IProcessMonitor` (`/proc/<pid>/comm` and `/proc/<pid>/cmdline` with Wine/Proton wrapper argument matching).
- Linux C1-only timer-paced keepalive mode (`--mode pulsed` auto-tunes sleep interval from `/sys/devices/system/cpu/cpu0/cpuidle/` strictly below deep C2/C3 residencies; manual override via `--pace-us <us>`) to block `C2`/`C3` (`CC6`) while keeping package power low and avoiding APU iGPU power-budget contention.
- Linux CMake build target in `CMakeLists.txt` with x86 `-mno-avx -mno-avx2 -mno-fma` isolation on `src/core/workload.cpp`, Release symbol stripping (`-s`), and optional `KEEPALIVE_LINUX_STATIC_STDLIB` (`-static-libgcc -static-libstdc++`) for portable cross-distro release binaries.
- Linux binary audit script (`scripts/audit_linux_binary.sh`) and multi-OS `build-linux-x64` jobs in `.github/workflows/ci.yml` and `.github/workflows/release.yml` (packaging `KeepAlive-<tag>-linux-x86_64.tar.gz` alongside Windows artifacts with combined `SHA256SUMS.txt`).
- Runtime Linux CLI flags (`--config`, `--mode`, `--pace-us`, `--allow-battery`, `--pause-on-start`, `--check`, `--quiet`) and POSIX signal controls (`SIGINT`/`SIGTERM` clean stop, `SIGUSR1` manual pause toggle, `SIGHUP` config reload) with `flock` single-instance guard.

### Changed
- Documented Linux vs Windows `pulsed` behavior, Zen 2 ACPI `C1`/`C2`/`C3` (`CC6`) latency findings, and Windows high-resolution timer handoff notes in `docs/CONFIGURATION.md` and `docs/ARCHITECTURE.md`.

### Fixed
- Removed redundant `-Wl,-Bstatic -lwinpthread -Wl,-Bdynamic` linker flags from `keepalive` in `CMakeLists.txt` that reverted `-static` back to dynamic linking before GCC's implicit `-lstdc++` on shared-enabled MinGW-w64 toolchains (such as MSYS2 UCRT64 in GitHub Actions).

## [0.2.0] - 2026-11-27

### Added
- Native Win32 Utilitarian / Industrial Apparatus UI with double-buffered GDI painting, custom owner-draw rocker switches, segmented workload selector, live Dark/Light system theme switching (`WM_SETTINGCHANGE` and `DwmSetWindowAttribute`), and Per-Monitor V2 `WM_DPICHANGED` dynamic layout rescaling.
- Live host CPU brand detection (via user-mode CPUID) and physical/logical core topology (`<CPU> // <P>C/<L>T`) in `MOD.01` telemetry header, live active/idle worker thread count, and version/PID telemetry stamp in the footer (`src/platform/win32/system_info.*`).
- Searchable Process Picker modal that sorts processes with visible windows (`[APP]`) ahead of background processes (`[BG ]`) without calling `OpenProcess`.
- Timed Pause (`15m`, `30m`, `1h`, and cancel) in both the control panel and system tray menu, backed by `PauseReason::TimedPause` in the deterministic core state machine.
- Opt-in **Start with Windows** toggle (`src/platform/win32/startup_shortcut.*`) creating or removing `%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup\KeepAlive.lnk` with zero Registry writes (default `OFF`).
- Optional global hotkey (`Ctrl+Alt+K`) backed by `RegisterHotKey` (`enable_hotkey`, default `false`).
- `PauseReason::SystemSuspend` handling on `PBT_APMSUSPEND` and clean shutdown handling on `WM_ENDSESSION`.
- `TaskbarCreated` tray icon recovery when `explorer.exe` restarts.
- GitHub Actions CI workflow (`.github/workflows/ci.yml`), automated Release workflow (`.github/workflows/release.yml`), auto-release category config (`.github/release.yml`), and public binary audit script (`scripts/audit_binary.ps1`).

### Changed
- Atomic `config.json` persistence via temporary `.tmp` write-and-replace and explicit error dialogs on malformed config load/reload.
- Split scheduling priority to `BELOW_NORMAL_PRIORITY_CLASS` for the process while keeping worker threads at `THREAD_PRIORITY_IDLE` so UI, timer, and hotkeys remain responsive under heavy CPU load.
- Cached lowercase UTF-16 whitelist entries inside `Win32ProcessMonitor` to eliminate per-poll heap allocations on the 300ms hot path.
- Skipped redundant UI repaints while the window is hidden in the tray or telemetry has not changed.
- Added Release-mode symbol stripping (`-s`) in `CMakeLists.txt` to reduce standalone `keepalive.exe` size.

## [0.1.0] - 2026-11-27

### Added
- Initial C++20 OS-agnostic core (`src/core/`): portable JSON configuration, deterministic policy state machine, and scalar register-bound integer ALU workload compiled without AVX/AVX2/FMA.
- Initial Windows 11 Win32 backend (`src/platform/win32/`): per-logical-core affinity worker pool with zero-CPU pause wait events, AC/DC power monitor, process whitelist and fullscreen D3D monitor, system tray icon, and minimalist native settings window.
- Self-contained core unit test suite (`tests/test_core.cpp`) and technical documentation (`docs/`).
