# Configuration

KeepAlive stores its settings in a portable `config.json` located in the same directory as `keepalive.exe`. If `config.json` does not exist on launch, KeepAlive creates it automatically with safe defaults.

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
| `workload_mode` | string | `"continuous"` | Worker loop mode. `"continuous"` runs the scalar integer loop uninterrupted at `IDLE` priority (most deterministic for `C6 = 0%`). `"pulsed"` inserts short `_mm_pause()` intervals to reduce power draw experimentally. |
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

- **Via UI (Recommended):** Open KeepAlive from the System Tray, toggle options or use `Pick Running App...` / `Browse .exe...` / `Remove` in the Pause Whitelist section. Changes save automatically to `config.json` and apply immediately.
- **Via Text Editor:** Choose `Open Config File` from the tray menu, edit `config.json`, save, and click `Reload Config` from the tray menu.
