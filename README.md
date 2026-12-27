# Trackk — The Charm

An open-source, hardware-agnostic BLE snowboarding run display, voice coach, and glove-friendly remote for **Waveshare ESP32-S3 Touch AMOLED** boards and any custom device implementing the [Trackk Charm BLE Protocol](PROTOCOL.md).

## One-Click Browser Installer (No Coding Required)

Plug your supported Waveshare board into USB, open Chrome or Edge, and flash directly from your browser:

**[Launch the Trackk Charm Web Flasher →](https://trackk-pro.github.io/trackk-charm/)**

The installer checks your chip and flash size, walks you through saving a private 4 MB factory flash backup first, verifies SHA-256 checksums for every partition image, and cleanly resets the ESP32-S3 when finished.

## Supported Boards

| PlatformIO Env | Board | Display | Flash | Touch | Status |
| --- | --- | --- | --- | --- | --- |
| `waveshare_206` | Waveshare ESP32-S3-Touch-AMOLED-2.06 | `410 × 502` Rect (`CO5300`) | 32 MB | `FT3168` | **Verified on hardware** |
| `waveshare_18` | Waveshare ESP32-S3-Touch-AMOLED-1.8 | `368 × 448` Rect (`SH8601` V1*) | 16 MB | `FT3168` | Community beta (compiles, awaiting hardware test) |
| `waveshare_175c` | Waveshare ESP32-S3-Touch-AMOLED-1.75C | `466 × 466` Round (`CO5300`) | 32 MB | `CST9217` | Community beta (compiles, awaiting hardware test) |
| Custom / BYO | Any BLE MCU, e-ink badge, or watch | Any | Any | Any | Implement [`PROTOCOL.md`](PROTOCOL.md) |

*\*On the 1.8" V2 hardware revision (`CO5300` + `CST820`), add `-DCHARM_USE_CO5300` for display init. Contributions adding CST820 or additional boards (ESP32-C6, M5Stack, LilyGO, e-ink) are welcome in `src/hal/boards/`.*

All three bundled boards share a single 16 MB-safe partition table (`partitions_charm.csv`), leaving the upper 16 MB untouched on 32 MB boards.

## Thank You to Paul O'Brien (@paulobrien / MoDaCo)

This side project was sparked directly by **Paul O'Brien** ([github.com/paulobrien](https://github.com/paulobrien), founder of MoDaCo) and his hands-on Waveshare ESP32-S3 Muse Gadget builds ([paulobrien/muse-gadget](https://github.com/paulobrien/muse-gadget), [paulobrien/muse-gadget-sdk](https://github.com/paulobrien/muse-gadget-sdk)), alongside the community 2.06" port ([Franzferdinan51/muse-gadget-206](https://github.com/Franzferdinan51/muse-gadget-206)).

Patterns inspired directly by Paul's work:
- **Verified flash backup before first write** (`tools/backup_flash.py` and the WebSerial flasher backup step).
- **Board-agnostic profiles and `rect`/`round` display geometry** (`src/hal/boards/`, `src/hal/display_layout.h`).
- **Lift-to-wake and wrist-flick speech** via the onboard `QMI8658` 6-axis IMU.
- **Tap-to-interrupt voice playback** and true-black AMOLED cards with circular progress rings.
- **ESP32-S3 USB-JTAG reset dance** in the Chrome WebSerial flasher.

## Four Glove-Friendly Screens

1. **Top Speed & Voice Coach** — Speed arc (`km/h` or `mph`), trail difficulty badge, turns / vertical / peak G tiles, and a tap-to-speak button powered by 53 offline `16 kHz` 4-bit IMA-ADPCM clips stored in flash (`include/voice_bank.h`).
2. **Turn Shape (Snow Track)** — Normalized 2D GPS carve path with tap-toggleable **Speed Heat** and **Toe / Heel** lenses plus a pulsing top-speed apex marker.
3. **How to Move** — Bilateral center-line G-load bars (Toe cyan, Heel coral, Switch violet), symmetry %, chatter readout, and a dynamic coaching cue (yes, including the `>= 65 km/h` *"Mach chicken!"* stinger).
4. **Glove Control & IMU** — Live phone recording status (`IDLE`, `RECORDING`, `ON LIFT`, `PAUSED`), live 6-axis G-meter bullseye, **2.0-second press-and-hold safety ring**, lift-to-wake toggle, and Paul O'Brien credit card.

Physical buttons: short-press `BOOT` (`GPIO 0`) cycles screens with gloves on; 1-second hold speaks the last run. Short-press `PWR` sleeps or wakes the AMOLED.

## Repository Layout

- `PROTOCOL.md` — Open BLE GATT + chunked JSON + IMA-ADPCM audio stream specification.
- `boards/` — PlatformIO board definitions (`2.06"`, `1.8"`, `1.75C`).
- `src/hal/` — Board profile selector, pinouts, and adaptive `rect`/`round` layout geometry.
- `assets/` — Trackk high-contrast AMOLED palette (`palette.json`) and voice phrase catalog (`voice/phrases.json`).
- `tools/` — Flash backup (`backup_flash.py`), voice bank generator (`generate_voice_bank.py`), WebSerial packager (`package_flasher.py`), serial CLI (`charm_cli.py`), and Charm Studio server (`charm_studio_server.py`).
- `preview/` — Browser-based Charm Studio preview supporting rectangular and round bezels.
- `flasher/` — Zero-install Chrome/Edge WebSerial installer deployed via GitHub Pages.

## Build From Source

```bash
# 1. Back up your board's factory flash first (auto-detects USB 303A:1001)
python tools/backup_flash.py --port auto

# 2. Build for your target board (waveshare_206 | waveshare_18 | waveshare_175c)
pio run -e waveshare_206
pio run -e waveshare_206 -t upload

# 3. Verify live hardware & push a demo run
python tools/charm_cli.py --verify
python tools/charm_cli.py --demo-tremblant --speak

# 4. Regenerate or localize the offline voice bank (macOS say + ffmpeg)
python tools/generate_voice_bank.py --voice Samantha --phrases assets/voice/phrases.json

# 5. Launch the local browser preview & controller on :8791
python tools/charm_studio_server.py --port 8791

# 6. Repackage firmware binaries for the WebSerial flasher
python tools/package_flasher.py
```

## License

MIT License — see [`LICENSE`](LICENSE). Built by [Trackk](https://github.com/trackk-pro).
