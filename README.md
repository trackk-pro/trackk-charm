# Trackk - The Charm

An open-source, hardware-agnostic BLE snowboarding run display, voice coach, and glove-friendly remote for **Waveshare ESP32-S3 Touch AMOLED** boards and any custom device implementing the [Trackk Charm BLE Protocol](PROTOCOL.md).

## One-Click Browser Installer (No Coding Required)

Plug your supported Waveshare board into USB, open Chrome or Edge, and flash directly from your browser:

**[Launch the Trackk Charm Web Flasher](https://trackk-pro.github.io/trackk-charm/)**

The installer checks your chip and flash size, walks you through saving a private 4 MB factory flash backup first, verifies SHA-256 checksums for every partition image, and cleanly resets the ESP32-S3 when finished.

## Supported Boards

| PlatformIO Env | Board | Display | Flash | Touch | Status |
| --- | --- | --- | --- | --- | --- |
| `waveshare_206` | Waveshare ESP32-S3-Touch-AMOLED-2.06 | `410 x 502` Rect (`CO5300`) | 32 MB | `FT3168` | **Verified on hardware** |
| `waveshare_18` | Waveshare ESP32-S3-Touch-AMOLED-1.8 | `368 x 448` Rect (`SH8601` V1*) | 16 MB | `FT3168` | Community beta (compiles, awaiting hardware test) |
| `waveshare_175c` | Waveshare ESP32-S3-Touch-AMOLED-1.75C | `466 x 466` Round (`CO5300`) | 32 MB | `CST9217` | Community beta (compiles, awaiting hardware test) |
| Custom / BYO | Any BLE MCU, e-ink badge, or watch | Any | Any | Any | Implement [`PROTOCOL.md`](PROTOCOL.md) |

*\*On the 1.8" V2 hardware revision (`CO5300` + `CST820`), add `-DCHARM_USE_CO5300` for display init. Contributions adding CST820 or additional boards (ESP32-C6, M5Stack, LilyGO, e-ink) are welcome in `src/hal/boards/`.*

`waveshare_206` and `waveshare_175c` use `partitions_charm_32mb.csv` (`19.875 MB` onboard LittleFS spool = up to `192` memos / ~40 minutes of offline voice memos with no SD card) while `waveshare_18` uses `partitions_charm.csv` (`3.875 MB` LittleFS = up to `40` memos / ~8 minutes), keeping `nvs`, `app0`, and `app1` at identical offsets and the firmware download at ~1.1 MB. Unsynced memos are never silently evicted. Inserting a MicroSD card into `2.06"` (`HSPI`/`SPI3_HOST`) or `1.8"` (`1-bit SD_MMC`) automatically enables the optional **SD Pro Vault** (`/trackk/memos/*.wav`, `/trackk/runs/*.json`, `/trackk/coach/*.adp`, and drop-in `/trackk/voices/<clipId>.adp` overrides) with zero overhead when empty.

## Thank You to Paul O'Brien (@paulobrien / MoDaCo)

This side project was sparked directly by **Paul O'Brien** ([github.com/paulobrien](https://github.com/paulobrien), founder of MoDaCo) and his hands-on Waveshare ESP32-S3 Muse Gadget builds ([paulobrien/muse-gadget](https://github.com/paulobrien/muse-gadget), [paulobrien/muse-gadget-sdk](https://github.com/paulobrien/muse-gadget-sdk)), alongside the community 2.06" port ([Franzferdinan51/muse-gadget-206](https://github.com/Franzferdinan51/muse-gadget-206)).

Patterns inspired directly by Paul's work:
- **Verified flash backup before first write** (`tools/backup_flash.py` and the WebSerial flasher backup step).
- **Board-agnostic profiles and `rect`/`round` display geometry** (`src/hal/boards/`, `src/hal/display_layout.h`).
- **Auto-180 zipper-charm orientation flip with touch lock** (`src/touch_imu.h`, `src/display_ui.h`).
- **NVS flash persistence and pocket auto-sleep** (`src/charm_prefs.h`, 30s idle display-off, wake on lift/tap/run).
- **Lift-to-wake, wrist-flick speech, and tap-to-interrupt voice playback** via `QMI8658` and `ES8311`.

## Five Glove-Friendly Screens (`v0.4.0`)

1. **Speed & Edge Hero Split** - Left half displays Top Speed + Average Speed; right half displays Toe & Heel median edge angles with a Peak edge marker line (or honest `GPS RIDE` Time + Distance fallback without board pods). Tap the top trail pill to cycle your last 5 NVS-saved runs offline.
2. **Turn Shape (64-Point Snow Track)** - Corridor-detrended GPS + IMU turn-inflection carve map with `GPS+IMU` / `GPS` provenance badge, tap-toggleable **Speed Heat** and **Toe / Heel** lenses, and pulsing top-speed apex marker.
3. **How to Move** - Variable-width bilateral turn bars (bar width proportional to real turn duration, height proportional to load) plus a scrollable and tap-to-page multi-sentence `COACH CUE` card synced from Trackk.
4. **Glove Control** - Live phone recording status, **2.0-second press-and-hold safety ring**, glove-sized `VOL +` / `VOL -` and `VOICE / CHIME / MUTE` controls saved in NVS, `WAKE + FLIP` toggle, `SUN 100% / DIM 35%` hardware AMOLED brightness toggle, and live cell voltage + charger state (`3.89V CC 300mA`).
5. **Dual-Mic Voice Note & Offline Ask Coach** - Switch between **VOICE MEMO** (chairlift Run Logger memos with `ES7210` dual-mic wind coherence filtering, 5-second `SNOW / CARVE / GEAR / LINE` glove quick-tags, offline LittleFS spool, optional MicroSD `.wav` Pro Vault, and automatic BLE sync) and **ASK COACH** (speak a question or tap `VS PREV` / `EDGES` / `DAY BEST` for an offline spoken Coach reply streamed straight back out of the Charm speaker).

### Physical Buttons & Battery Protection (`v0.4.0`)

- **TOP button (`BOOT`, `GPIO 0`):** short click advances screens (or stops an active memo); **double-click** jumps straight to Screen 5 and starts/stops a voice memo with thick mittens; 1-second hold speaks the last run; hold while plugging USB-C forces flash download mode.
- **BOTTOM button (`PWR`, `AXP2101`):** single click wakes from cold off (`128 ms`) or toggles screen sleep; **2.5-second hold** plays a descending chime, shows `POWER OFF`, and shuts the PMU down cleanly while USB charging continues; **6-second hold** remains the emergency hardware cutoff.
- **AXP2101 LiPo Charger & Overnight Guard:** explicitly configures safe `300 mA` CC / `4.20 V` CV charging (`50 mA` pre-charge below `3.0 V`, `25 mA` termination, `TS` disabled for 2-wire MX1.25 cells), always auto-sleeps the AMOLED after `30 s` on battery (`60 s` on USB) even when `WAKE+FLIP` is `OFF`, auto-shuts off after `30 min` unlinked off-USB (`~25 uA`), and reserves battery life with clean shutdown at `3.40 V` / `<= 4%` before deep-drain UVLO.

## Build From Source

```bash
# 1. Back up your board's factory flash first (auto-detects USB 303A:1001)
python tools/backup_flash.py --port auto

# 2. Build for your target board (waveshare_206 | waveshare_18 | waveshare_175c)
pio run -e waveshare_206
pio run -e waveshare_206 -t upload

# 3. Verify live hardware, inspect live PMU charging, & push a demo run
python tools/charm_cli.py --verify
python tools/charm_cli.py --pmu
python tools/charm_cli.py --monitor-power 50
python tools/charm_cli.py --demo-tremblant --speak

# 4. Launch the local browser preview & controller on :8791
python tools/charm_studio_server.py --port 8791

# 5. Repackage firmware binaries for the WebSerial flasher
python tools/package_flasher.py
```

## License

MIT License. Built by [Trackk](https://github.com/trackk-pro).
