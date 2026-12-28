# KeepAlive

KeepAlive is a lightweight, 100% user-mode C++20 utility for Windows 11 (native Win32 system tray UI) and Linux (headless CLI/daemon). It keeps every logical CPU core out of deep idle (`CC6`) during AC idle and light desktop usage using ultra-light register-bound integer ALU work at lowest OS priority, while pausing cleanly to `0.0%` CPU during whitelisted games, fullscreen 3D applications, battery operation, or manual pause.

## Key Characteristics

- **100% User-Mode:** Zero kernel drivers, zero MSR access, zero permanent OS or power-plan changes.
- **Zero Gaming Overhead:** Automatically pauses all workers to `0.0%` CPU via OS event sleep when a whitelisted app or fullscreen D3D game is detected, and resumes with `0 ms` delay upon exit.
- **Battery Aware:** Automatically pauses on battery (DC) by default, with an optional user override and low-battery safeguard threshold.
- **Minimalist Minimize-to-Tray UI:** Native Win32 settings window (`ComCtl32` v6 + Per-Monitor DPI + dark/light title bar) with a built-in App Pause Whitelist Manager (`Pick Running App...`, `Browse .exe...`, `Remove`) persisted to a portable `config.json`.
- **Portable Single Executable:** Static-linked Win32 GUI binary (`< 1 MB` typical, `< 10 MB` RAM), manual startup by default.

## Quick Build (Windows, MinGW-w64 + CMake + Ninja)

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
.\build\keepalive_core_tests.exe
```

Run `build\keepalive.exe` to start. On first launch, `config.json` is automatically generated in the same directory as the executable.

## Quick Build (Linux, GCC + CMake + Ninja)

```bash
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux
./build-linux/keepalive_core_tests
./build-linux/keepalive
```

To detach and run in the background as a POSIX daemon (with built-in control commands):

```bash
./build-linux/keepalive -d --log-file /tmp/keepalive.log
./build-linux/keepalive --status
./build-linux/keepalive --stop
```

`continuous` (`100% C0` on all logical cores at `SCHED_IDLE` priority) is the recommended default on both Windows and Linux for maximum stability against Zen 2 low-load and boost-transient resets. Two additional modes are supported:

- `--mode relax`: Pure `C0` `PAUSE`-dominated loop (`0%` `C1`/`C2`/`C3`, zero OS sleep, zero timer overhead) that lowers dynamic CPU power and temperatures significantly when paired with disabled/capped CPU boost (`boost=0` on Linux), leaving APU package power headroom free for the integrated GPU.
- `--mode pulsed`: Optional experimental Linux C1-only `clock_nanosleep` pacing mode.

## Documentation

- [Architecture](docs/ARCHITECTURE.md)
- [Configuration](docs/CONFIGURATION.md)
- [Build and Testing](docs/BUILD_AND_TEST.md)
