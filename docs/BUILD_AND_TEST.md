# Build and Testing

## Prerequisites (Windows)

- MinGW-w64 GCC (`g++` supporting C++20, verified with GCC 15.2.0)
- CMake 3.20 or newer (verified with CMake 4.5.0)
- Ninja build system

## Configure and Build

From the repository root:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Build outputs:
- `build/keepalive.exe` -- Static-linked portable Windows GUI executable.
- `build/keepalive_core_tests.exe` -- Standalone unit test executable for `src/core/`.

## Running Unit Tests

```powershell
.\build\keepalive_core_tests.exe
```

All assertions cover:
- State machine priority resolution (`Manual > Game > Fullscreen > Battery > Active`).
- Case-insensitive process whitelist matching and instant resume behavior.
- Battery threshold edge cases (`allow_on_battery` off vs on, above/below threshold).
- Portable `config.json` serialization and deserialization roundtrip.

## Auditing the Release Binary

Verify binary size (`< 5 MB`), Windows GUI subsystem, and static linking (no external MinGW runtime DLLs such as `libstdc++-6.dll`, `libgcc_s_seh-1.dll`, or `libwinpthread-1.dll`):

```powershell
Get-Item build\keepalive.exe | Select-Object Name, Length
objdump -p build\keepalive.exe | Select-String -Pattern "Subsystem|DLL Name:"
```

Expected checks:
1. Binary size is strictly below `5 MB`.
2. PE subsystem is `Windows GUI` (no console window).
3. Imported DLL list contains only standard Windows system DLLs (no external MinGW runtime DLLs).

## Live Hardware Verification

After automated tests pass, verify live behavior on Windows:
1. On AC idle, confirm all `Core C6 Residency` sensors drop to `0.0%` in HWiNFO64 with stable temperatures and responsive UI.
2. Launch a whitelisted game and confirm KeepAlive pauses to `0.0%` CPU in Task Manager with full game performance.
3. Close the game and confirm KeepAlive resumes within `< 500 ms`.
4. Unplug AC power (with `Allow on Battery (DC)` unchecked) and confirm immediate `Paused: Battery` transition at `0.0%` CPU, then reconnect AC to confirm resume.

## Building and Running on Linux (Fedora)

### Prerequisites (Linux)

- GCC (`g++` supporting C++20) or Clang
- CMake 3.20 or newer
- Ninja build system

On Fedora:

```bash
sudo dnf install --setopt=install_weak_deps=False gcc-c++ cmake ninja-build
```

### Configure, Build, and Test (Linux)

Use a separate build directory (for example `build-linux/`) if the repository also contains a Windows `build/` directory:

```bash
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux
./build-linux/keepalive_core_tests
```

Build outputs:
- `build-linux/keepalive` -- Lightweight native Linux CLI/daemon binary.
- `build-linux/keepalive_core_tests` -- Standalone unit test binary for `src/core/`.

For portable cross-distro release builds (linking `libgcc` and `libstdc++` statically, requires static C++ runtime libraries such as Ubuntu `g++` or Fedora `libstdc++-static`):

```bash
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DKEEPALIVE_LINUX_STATIC_STDLIB=ON
cmake --build build-linux
bash scripts/audit_linux_binary.sh \
  --binary build-linux/keepalive \
  --workload-obj build-linux/CMakeFiles/keepalive_core.dir/src/core/workload.cpp.o \
  --require-static-stdlib
```

### Running and Live Verification (Linux)

Inspect detected CPU cores, `/sys/class/power_supply` AC/battery status, and policy evaluation without starting workers:

```bash
./build-linux/keepalive --check
```

Run KeepAlive in the foreground (defaults to `continuous` mode, `100% C0` across all logical cores):

```bash
./build-linux/keepalive
```

For low-power `100% C0` protection (zero `C1`/`C2`/`C3`, zero timer/HPET wakeups) using `PAUSE`-dominated loops -- ideal when CPU boost is disabled/capped on shared-PPT APUs to keep integrated GPU clocks free:

```bash
./build-linux/keepalive --mode relax
```

For experimental low-power C1-only protection on Linux APUs (blocks deep `C2`/`C3` `CC6` states via sub-residency `clock_nanosleep` pacing, though it still allows `C0`/`C1` and single-core boost transitions):

```bash
./build-linux/keepalive --mode pulsed
```

#### Running as a Background Daemon

Detach KeepAlive into a background POSIX daemon (double-fork + `setsid()`, synced startup check):

```bash
./build-linux/keepalive -d --log-file /tmp/keepalive.log
```

Manage the running daemon without looking up PIDs manually:

```bash
./build-linux/keepalive --status
./build-linux/keepalive --toggle-pause
./build-linux/keepalive --reload
./build-linux/keepalive --stop
```

Optional daemon flags:
- `-d, --daemon` -- Detach and run in the background; the parent exits `0` only after lock acquisition and worker initialization succeed.
- `--log-file <path>` -- Append status and error logs to a file (defaults to `/dev/null` in daemon mode).
- `--pid-file <path>` -- Write the daemon PID to a custom file and target that file when using `--status` / `--stop` / `--reload` / `--toggle-pause`.

#### Autostart via `systemd --user`

For automatic startup on login, install the binary to `~/.local/bin/keepalive` and enable the included `resources/keepalive.service` unit (keep `Type=simple` without `-d` under systemd):

```bash
install -Dm755 build-linux/keepalive ~/.local/bin/keepalive
install -Dm644 resources/keepalive.service ~/.config/systemd/user/keepalive.service
systemctl --user daemon-reload
systemctl --user enable --now keepalive.service
```

Runtime controls:
- `Ctrl+C` (`SIGINT`) or `SIGTERM` -- Stop all worker threads cleanly and exit.
- `kill -USR1 <pid>` (`SIGUSR1`) or `--toggle-pause` -- Toggle manual pause (`0.0%` CPU) / resume.
- `kill -HUP <pid>` (`SIGHUP`) or `--reload` -- Reload `config.json` from disk without restarting.
- Optional overrides: `--config <path>`, `--mode continuous|relax|pulsed`, `--pace-us <us>`, `--allow-battery`, `--pause-on-start`, `--quiet`.

Live hardware checks on Linux:
1. Confirm `C3`/`CC6` residency drops near `0%` on AC idle via `sudo cpupower monitor` or `sudo turbostat`.
2. Confirm every `ka-cpu*` worker runs at `SCHED_IDLE` (`CLS=IDL`) with 1:1 CPU affinity via `ps -L -C keepalive -o pid,tid,cls,psr,stat,comm`.
3. Send `./build-linux/keepalive --toggle-pause` (or `kill -USR1 <pid>`) or unplug AC power and confirm `0.0%` CPU usage while paused.
