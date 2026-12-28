# Configuration

KeepAlive stores its settings in a portable `config.json` located in the same directory as the `keepalive` binary (`keepalive.exe` on Windows, `keepalive` on Linux). If `config.json` does not exist on launch, KeepAlive creates it automatically with safe defaults.

## Default `config.json`

```json
{
  "workload_mode": "continuous",
  "poll_interval_ms": 300,
  "auto_pause_on_fullscreen_d3d": true,
  "allow_on_battery": false,
  "battery_pause_below_percent": 25,
  "start_minimized": false,
  "enable_hotkey": false,
  "game_whitelist": [
    "osu!.exe",
    "RobloxPlayerBeta.exe",
    "GeometryDash.exe",
    "bf1.exe",
    "reverse1999.exe",
    "javaw.exe",
    "Adobe Premiere Pro.exe"
  ]
}
```

## Field Reference

| Field | Type | Default | Description |
| :--- | :--- | :--- | :--- |
| `workload_mode` | string | `"continuous"` | Worker loop mode. `"continuous"` runs the scalar integer loop uninterrupted at lowest priority (`C0 = 100%`, zero idle states). `"relax"` keeps cores strictly in `C0 = 100%` (`0%` `C1`/`C2`/`C3`, zero sleep) using `PAUSE`-dominated loops to reduce dynamic CPU power when CPU boost is capped/disabled. `"pulsed"` (experimental) uses auto-tuned C1-only `clock_nanosleep` pacing on Linux; on Windows, `"pulsed"` currently inserts short `_mm_pause()` intervals without OS sleep. |
| `poll_interval_ms` | integer | `300` | Interval in milliseconds for checking running processes and fullscreen state. Clamped internally to `100..2000` ms. |
| `auto_pause_on_fullscreen_d3d` | boolean | `true` | Automatically pauses workers when Windows reports a fullscreen Direct3D application (`QUNS_RUNNING_D3D_FULL_SCREEN`). |
| `allow_on_battery` | boolean | `false` | When `false`, workers automatically pause whenever AC power is disconnected (`Paused: Battery`). |
| `battery_pause_below_percent` | integer | `25` | Safety threshold (`0..100`) used when `allow_on_battery` is `true`; workers pause if battery charge drops below this percentage. |
| `start_minimized` | boolean | `false` | When `true`, launches directly hidden in the System Tray without showing the settings window. |
| `enable_hotkey` | boolean | `false` | When `true`, registers the global `Ctrl+Alt+K` hotkey via `RegisterHotKey` (no input hook) to toggle manual pause or cancel an active timed pause. |
| `game_whitelist` | string array | See above | Case-insensitive list of executable filenames (e.g., `"osu!.exe"`). Whenever any listed executable is running, workers pause immediately and resume immediately upon exit. |

## Atomic Saves and Startup Shortcut

- `config.json` is written atomically via a temporary `.tmp` file before replacing the target file to prevent truncation on unexpected power loss.
- The **Start with Windows (Opt-In)** switch in the UI is queried live from `%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup\KeepAlive.lnk` and is intentionally not stored in portable `config.json`.

## Editing Configuration

- **Via UI (Recommended on Windows):** Open KeepAlive from the System Tray, toggle options or use `Pick Running App...` / `Browse .exe...` / `Remove` in the Pause Whitelist section. Changes save automatically to `config.json` and apply immediately.
- **Via Text Editor:** Choose `Open Config File` from the tray menu (Windows) or open `config.json` directly (Linux), edit and save, then click `Reload Config` (Windows) or send `SIGHUP` (Linux).

## Platform Notes: Pulsed / C1-Only Pacing (Linux vs Windows)

Hardware verification on an AMD Ryzen 7 4700U (Zen 2 Renoir, 8C/8T) revealed an important APU power-budget tradeoff and C-state mapping:

- **Zen 2 ACPI C-State Mapping:**
  - `C1` (`ACPI FFH MWAIT 0x0`, latency `1 us`, residency `2 us`) maps to shallow clock-gated `CC1` without core power-gating.
  - `C2` (`ACPI IOPORT 0x414`, latency `350 us`, residency `700 us`) and `C3` (`ACPI IOPORT 0x415`, latency `400 us`, residency `800 us`) both enter core `CC6` power-gating (with `C3` allowing deeper package/SoC idle).
- **APU Power Contention in Pure `C0` (`continuous` vs `relax`):** Spinning all 8 cores continuously at `100%` `C0` with Precision Boost enabled (`boost = 1`) consumes the full ~18 W package power limit (PPT/STAPM) shared with the integrated Radeon GPU, which can throttle iGPU clocks (e.g., down to `200-400 MHz`) and cause desktop/terminal animations to drop frames. Pairing `relax` (`PAUSE`-dominated `100% C0`, zero `C1`/`C2`/`C3`, zero timer/HPET wakeups) with `boost = 0` (`2.0 GHz` base clock on 4700U) drops total APU package draw to `~4-9 W` (`~64 C`) while keeping all 8 cores strictly in `C0` and leaving full power headroom for the iGPU (`1475-1600 MHz`).
- **Linux `pulsed` Behavior (Experimental):** On Linux, `pulsed` automatically inspects `/sys/devices/system/cpu/cpu0/cpuidle/` and sleeps each worker for ~35% of the shallowest deep-idle residency (`245 us` on 4700U via `clock_nanosleep` with `PR_SET_TIMERSLACK = 10 us`). Live `cpupower monitor` measurements confirm `C2 = 0.00%` and `C3 = 0.00%` across all 8 cores with ~67-89% `C1` residency and lower core power draw. However, because cores still perform tens of thousands of `C0 <-> C1` transitions per second and still allow single-core boost voltage/frequency swings (`1.38-4.17 GHz`), `pulsed` is strictly experimental; `continuous` (`100% C0`, zero idle transitions, uniform all-core frequency/voltage) remains the recommended default for maximum stability on affected Zen 2 units.
- **Windows `pulsed` Behavior (Note for Windows Maintainers):** On Windows, `pulsed` currently executes `512` scalar xorshift steps + `64` `_mm_pause()` hints with no OS sleep, so workers remain in `100%` `C0`. Bringing C1-only low-power pacing to Windows should be implemented and validated natively on Windows 11 (for example by evaluating `CreateWaitableTimerExW(..., CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, ...)` or sub-millisecond waitable timer resolution alongside HWiNFO64 `Core C6 Residency` checks, since Windows default timer granularity is coarser than Linux `hrtimer` and must stay strictly below the `C2`/`C3` target residency window to keep `Core C6 Residency = 0.0%`).
