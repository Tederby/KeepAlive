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
