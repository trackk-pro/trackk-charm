# Trackk Charm BLE Protocol Specification (`v1`)

The Trackk Charm protocol is open and hardware-agnostic. Any wearable, dev board, e-ink display, speaker badge, or smartwatch that exposes this BLE GATT service works directly with Trackk's mobile app companion module, regardless of screen size, shape, or MCU.

## 1. BLE GATT Service & Advertising

- **Advertised device name:** `Trackk Charm` (placed in the **scan response** so the 128-bit UUID fits within the 31-byte legacy advertising cap)
- **Advertising data:** Flags (`LE General Discoverable | BR/EDR Not Supported`) + `CHARM_SERVICE_UUID`
- **Preferred MTU:** `247` bytes (`244` ATT payload, chunk payload `<= 180` bytes for safe iOS/Android coexistence)

| Role | UUID | Properties | Direction |
| --- | --- | --- | --- |
| Service | `7a4c0001-b5a3-f393-e0a9-e50e24dcca9e` | Primary | — |
| Control RX | `7a4c0002-b5a3-f393-e0a9-e50e24dcca9e` | `WRITE`, `WRITE_NR` | Phone → Charm |
| Audio Stream | `7a4c0003-b5a3-f393-e0a9-e50e24dcca9e` | `WRITE_NR` | Phone → Charm (optional) |
| Status TX | `7a4c0004-b5a3-f393-e0a9-e50e24dcca9e` | `READ`, `NOTIFY` | Charm → Phone |

### WIT IMU Coexistence

Trackk rides stream high-rate IMU packets from multiple WIT `WT9011DCL` pods simultaneously. A Charm MUST keep BLE writes infrequent (only on run completion, recording state transitions, or explicit taps) and let the mobile app discover it through a UUID-filtered scan slot so active pod streams never stall.

## 2. Control Channel Chunk Framing (`RX 7a4c0002`)

Every UTF-8 JSON message written to `RX` uses a 1-byte header so payloads larger than a single BLE packet reassemble reliably:

| Byte 0 | Meaning | Layout |
| --- | --- | --- |
| `0x00` | Single-frame message | `[0x00, ...utf8_json]` |
| `0x40` | Start chunk (seq `0`) | `[0x40, total_chunks, ...utf8_slice]` |
| `0x80 \| seq` | Continuation chunk (`seq = 1..total-1`) | `[0x80 \| seq, ...utf8_slice]` |

USB serial transport accepts the exact same JSON messages newline-delimited (`\n`) without the binary header byte.

## 3. Optional Audio Stream Framing (`Audio 7a4c0003`)

Devices with a speaker may accept raw `16 kHz` mono 4-bit IMA-ADPCM clips streamed directly from the phone:

```
[0xAD, flags, ...ima_adpcm_bytes]
```

- `flags & 0x01`: Reset stream buffer (first packet of clip).
- `flags & 0x02`: End of clip; interrupt current playback and play immediately.

## 4. Phone → Charm Messages

### `run` — Push completed run telemetry

```json
{
  "t": "run",
  "ord": 4,
  "sport": "snowboard",
  "units": "metric",
  "speak": 1,
  "trail": "Flying Mile",
  "diff": "blue",
  "spd": 68.4,
  "turns": 32,
  "toe": 16,
  "heel": 16,
  "sw": 4,
  "drop": 312,
  "dist": 1840,
  "dur": 142,
  "g": 2.1,
  "chat": 0.18,
  "trk": [520, 30, 22, 420, 75, 31],
  "kinds": "THTHTH",
  "loads": [11, 12, 14, 13, 16, 15]
}
```

- `spd`: Top speed in **km/h** (render as `mph` when `units == "imperial"`).
- `trk` (optional): Flattened `[x, y, speedKmh, ...]` triplets normalized to `0..1000`.
- `kinds` (optional): One char per turn (`T`/`H` regular toe/heel, `t`/`h` switch toe/heel, `L`/`R` unlabelled side A/B).
- `loads` (optional): Peak turn G multiplied by `10` (e.g. `21` = `2.1 G`).
- `drop`: Vertical drop in meters (`0` when altitude is unavailable; omit speech when `0`).

### `rec` — Recording state update

```json
{ "t": "rec", "st": "recording", "sec": 862, "runs": 4, "canEnd": 1 }
```

`st` is one of `"idle"`, `"recording"`, `"paused"`, or `"lift"`.

### `say`, `mute`, `page`, `ping`

```json
{ "t": "say" }
{ "t": "mute" }
{ "t": "page", "p": 0 }
{ "t": "ping" }
```

## 5. Charm → Phone Messages (`TX 7a4c0004` & USB Serial)

### `hello` — Device identity, capabilities & health

```json
{
  "t": "hello",
  "fw": "0.2.0",
  "name": "Trackk Charm",
  "board": "waveshare-s3-amoled-206",
  "shape": "rect",
  "w": 410,
  "h": 502,
  "bat": 94,
  "usb": 1,
  "pmu": 1,
  "disp": 1,
  "touch": 1,
  "imu": 1,
  "audio": 1,
  "ble": 1,
  "link": 1
}
```

`board`, `shape` (`"rect"` | `"round"` | `"headless"`), `w`, and `h` are optional capability fields so third-party builds can advertise their hardware cleanly.

### `act` — Glove remote action

```json
{ "t": "act", "cmd": "pause" }
```

Supported `cmd` values: `"pause"`, `"resume"`, `"end_run"`, `"speak"`. The Trackk reference firmware requires a **2.0-second press-and-hold** on screen before emitting remote recording commands.

## 6. Build Your Own Charm Checklist

1. Expose `CHARM_SERVICE_UUID`, `CHARM_RX_CHAR_UUID`, and `CHARM_TX_CHAR_UUID`.
2. Split `advData` (flags + UUID) and `scanResp` (device name) if using legacy BLE advertising.
3. Reassemble `0x00` / `0x40` / `0x80|seq` frames on `RX` and parse `run`, `rec`, `say`, `mute`, and `ping`.
4. Notify `hello` on connect and after `ping` with your own `board`, `shape`, `w`, and `h`.
5. For Waveshare ESP32-S3 boards, copy a header in `src/hal/boards/`, add a `[env:<board>]` block in `platformio.ini`, and open a PR!
