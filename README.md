# Trackk — The Charm

A clip-on snowboarding run display, voice coach, and glove-friendly remote built for the **Waveshare ESP32-S3-Touch-AMOLED-2.06** (`410 × 502` QSPI AMOLED, `FT3168` touch, `ES8311` speaker, `QMI8658` 6-axis IMU, `AXP2101` PMIC, `32 MB` Flash, `8 MB` PSRAM), paired over BLE 5.0 with the Trackk mobile app.

## Thank You to Paul O'Brien (@paulobrien / MoDaCo)

This project was directly inspired by **Paul O'Brien** ([github.com/paulobrien](https://github.com/paulobrien), founder of MoDaCo) and his hands-on work bringing Meta's open-source `muse-gadget-sdk` to Waveshare ESP32-S3 Touch AMOLED boards ([paulobrien/muse-gadget](https://github.com/paulobrien/muse-gadget), [paulobrien/muse-gadget-sdk](https://github.com/paulobrien/muse-gadget-sdk)), alongside the community 2.06" board port ([Franzferdinan51/muse-gadget-206](https://github.com/Franzferdinan51/muse-gadget-206)).

Key patterns borrowed from Paul's work:
- **Flash backup before first write** (`tools/backup_flash.py`, inspired by `flash_muse.py`).
- **Lift-to-wake & wrist-flick speech** using the onboard `QMI8658` 6-axis IMU.
- **Tap-to-interrupt voice playback** and true-black AMOLED high-contrast cards with circular progress rings.
- **Chunked BLE GATT JSON + streamed 4-bit IMA-ADPCM voice protocol** so the phone can send telemetry or custom speech without interfering with WIT IMU sensors.

## Features

1. **Screen 1 — Top Speed Hero & Voice Coach:** Large AMOLED speed arc (`km/h` or `mph`), trail difficulty badge, turns / vertical / peak G tiles, and a one-tap **Speak** pill backed by a 16 kHz 4-bit IMA-ADPCM voice bank stored in flash (`include/voice_bank.h`).
2. **Screen 2 — Turn Shape (Snow Track):** Renders Trackk's normalized 2D GPS carve path (`RunSnowTrackV1`) with tap-toggleable **Speed Heat** and **Toe / Heel** lenses plus a pulsing top-speed apex marker.
3. **Screen 3 — How to Move (Turn Rhythm & Edge Load):** Bilateral center-line G-load graph (Toe-side cyan above, Heel-side coral orange below, Switch violet) with Toe/Heel symmetry %, chatter readout, and a dynamic CASI coaching cue.
4. **Screen 4 — Glove Control & IMU:** Live phone recording state (`IDLE`, `RECORDING`, `ON LIFT`, `PAUSED`), live 6-axis QMI8658 G-meter bullseye, a **2.0-second press-and-hold safety ring** (mirroring Trackk's Watch stop protection), lift-to-wake toggle, and Paul O'Brien attribution.
5. **Physical Button Support:** Short-press `BOOT` (`GPIO 0`) cycles screens with gloves on; 1-second hold speaks the last run. Short-press `PWR` sleeps/wakes the AMOLED panel.

## Quick Commands

```bash
# 1. Back up factory flash before first write
.venv/bin/python tools/backup_flash.py --port /dev/cu.usbmodem101

# 2. Regenerate the on-device 16 kHz IMA-ADPCM snowboard voice bank
.venv/bin/python tools/generate_voice_bank.py

# 3. Build & flash firmware
.venv/bin/pio run -t upload

# 4. Verify live hardware & push Mont-Tremblant demo run over USB
.venv/bin/python tools/charm_cli.py --verify
.venv/bin/python tools/charm_cli.py --demo-tremblant --speak

# 5. Launch the local Charm Studio browser preview & live USB controller
.venv/bin/python tools/charm_studio_server.py
```
