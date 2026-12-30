# Trackk Charm BLE Protocol Specification (`v1` / Firmware `0.4.0`)

The Trackk Charm protocol is open and hardware-agnostic. Any wearable, dev board, e-ink display, speaker badge, or smartwatch that exposes this BLE GATT service works directly with Trackk's mobile app companion module, regardless of screen size, shape, or MCU. All `v0.3.x` and `v0.4.x` fields are additive and optional so earlier senders and third-party devices remain fully compatible.

## 1. BLE GATT Service & Advertising

- **Advertised device name:** `Trackk Charm` (placed in the **scan response** so the 128-bit UUID fits within the 31-byte legacy advertising cap)
- **Advertising data:** Flags (`LE General Discoverable | BR/EDR Not Supported`) + `CHARM_SERVICE_UUID`
- **Preferred MTU:** `247` bytes (`244` ATT payload, chunk payload `<= 180` bytes for safe iOS/Android coexistence)

| Role | UUID | Properties | Direction |
| --- | --- | --- | --- |
| Service | `7a4c0001-b5a3-f393-e0a9-e50e24dcca9e` | Primary | - |
| Control RX | `7a4c0002-b5a3-f393-e0a9-e50e24dcca9e` | `WRITE`, `WRITE_NR` | Phone -> Charm |
| Audio Stream | `7a4c0003-b5a3-f393-e0a9-e50e24dcca9e` | `WRITE_NR` | Phone -> Charm (optional) |
| Status TX | `7a4c0004-b5a3-f393-e0a9-e50e24dcca9e` | `READ`, `NOTIFY` | Charm -> Phone |

### WIT IMU Coexistence

Trackk rides stream high-rate IMU packets from multiple WIT `WT9011DCL` pods simultaneously. A Charm MUST keep BLE writes infrequent (only on run completion, recording state transitions, or explicit taps) and let the mobile app discover it through a UUID-filtered scan slot so active pod streams never stall.

## 2. Control Channel Chunk Framing (`RX 7a4c0002`)

Every UTF-8 JSON message written to `RX` uses a 1-byte header so payloads larger than a single BLE packet reassemble reliably (up to `63` chunks / `~6 KB`):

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

## 4. Phone -> Charm Messages

### `run` (Push completed run telemetry)

```json
{
  "t": "run",
  "ord": 5,
  "sport": "snowboard",
  "units": "metric",
  "speak": 1,
  "trail": "Catedral 2000",
  "diff": "blue",
  "spd": 48.5,
  "avg": 37.6,
  "tem": 38.4,
  "hem": 31.2,
  "epk": 51.0,
  "tsrc": "gi",
  "turns": 22,
  "toe": 12,
  "heel": 10,
  "sw": 0,
  "drop": 0,
  "dist": 366,
  "dur": 35,
  "g": 2.8,
  "chat": 0.79,
  "trk": [520, 20, 22, 680, 62, 31],
  "kinds": "TTHTHT",
  "loads": [13, 22, 18, 18, 21, 20],
  "durs": [14, 18, 15, 17, 22, 16],
  "cue": "Run 5 on Catedral 2000: 35s, avg 37.6 km/h, top 48.5 km/h. Toe med 38 deg vs Heel 31 deg (peak 51 deg)."
}
```

- `spd`: Top speed in **km/h** (render as `mph` when `units == "imperial"`).
- `avg` (optional, `v0.3.0`): Average speed in **km/h**. Firmware falls back to `dist / dur * 3.6` when omitted.
- `tem`, `hem`, `epk` (optional, `v0.3.0`): Toe median edge angle, Heel median edge angle, and overall max peak edge angle in degrees (`0` or omitted on phone-only rides without board IMU pods).
- `tsrc` (optional, `v0.3.0`): Snow track provenance (`"gi"` = GPS corridor detrended + IMU turn inflections fused; `"g"` = GPS-only).
- `trk` (optional): Flattened `[x, y, speedKmh, ...]` triplets normalized to `0..1000`, up to `64` points (`192` integers).
- `kinds` (optional): One char per turn (`T`/`H` regular toe/heel, `t`/`h` switch toe/heel, `L`/`R` unlabelled side A/B), up to `40` turns.
- `loads` (optional): Sustained turn G multiplied by `10` (e.g. `21` = `2.1 G`).
- `durs` (optional, `v0.3.0`): Per-turn duration in tenths of a second (e.g. `24` = `2.4 s`), aligned 1:1 with `kinds` and `loads`.
- `cue` (optional, `v0.3.0`): Printable ASCII multi-sentence coaching summary (`<= 280` chars) for scrollable display on Pane 3.
- `drop`: Vertical drop in meters (`0` when altitude is unavailable; omit speech when `0`).

### `rec` (Recording state update)

```json
{ "t": "rec", "st": "recording", "sec": 862, "runs": 4, "canEnd": 1 }
```

`st` is one of `"idle"`, `"recording"`, `"paused"`, or `"lift"`.

### Control & Studio Commands

```json
{ "t": "say" }
{ "t": "mute" }
{ "t": "page", "p": 0 }
{ "t": "ping" }
{ "t": "pmu" }
{ "t": "pmu_reset_gauge" }
{ "t": "storage" }
{ "t": "sd_probe" }
{ "t": "memo_pull", "id": 14 }
{ "t": "memo_ack", "id": 14, "ok": 1 }
{ "t": "coach_txt", "q": "How did my heel edge look?", "txt": "Run 5 heel median was 31 deg vs 38 deg toe. Sink hips earlier on heel entry." }
{ "t": "run_next" }
{ "t": "vol", "v": 65, "m": 0 }
{ "t": "bright", "dim": 1 }
{ "t": "flip", "on": 1 }
{ "t": "net", "on": 0 }
```

`vol.m` audio modes: `0` = `VOICE`, `1` = `CHIME`, `2` = `MUTE`.
`net.on` Coach voice recognition mode: `0` = `OFFLINE` (strictly on-device default), `1` = `ONLINE` (cloud-assisted speech recognition with automatic offline fallback).

## 5. Charm -> Phone Messages (`TX 7a4c0004` & USB Serial)

### `hello` (Device identity, capabilities & health)

```json
{
  "t": "hello",
  "fw": "0.4.0",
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
  "link": 1,
  "vol": 65,
  "amode": 0,
  "dim": 0,
  "wake": 1,
  "runs": 3
}
```

`board`, `shape` (`"rect"` | `"round"` | `"headless"`), `w`, `h`, `vol`, `amode`, `dim`, `wake`, and `runs` are optional capability fields so third-party builds can advertise their hardware cleanly. `hello` is kept `<= 241` bytes so single-frame BLE GATT notifications fit inside a 247-byte ATT MTU (`244` bytes payload).

### `pmu` (Live PMU & LiPo charger diagnostics, `v0.3.2`)

Emitted on boot and in response to `{ "t": "pmu" }` or `{ "t": "pmu_reset_gauge" }`:

```json
{
  "t": "pmu",
  "bat": 21,
  "conn": 1,
  "usb": 1,
  "chg": 1,
  "st": "cc",
  "vbat": 3894,
  "vbus": 5204,
  "vsys": 4130,
  "ichg": 300
}
```

`st` is the AXP2101 charger state (`"tri"`, `"pre"`, `"cc"`, `"cv"`, `"done"`, `"stop"`). Voltages are in millivolts (`mV`); `ichg` is the configured constant-current target in milliamps (`mA`).

### `act` (Glove remote action)

```json
{ "t": "act", "cmd": "pause" }
```

Supported `cmd` values: `"pause"`, `"resume"`, `"end_run"`, `"speak"`. The Trackk reference firmware requires a **2.0-second press-and-hold** on screen before emitting remote recording commands.

### `storage` (Internal LittleFS & optional MicroSD Pro Vault telemetry, `v0.4.0`)

Emitted on boot, on `ping`, after memo saves/syncs, and in response to `{ "t": "storage" }` or `{ "t": "sd_probe" }`:

```json
{
  "t": "storage",
  "mic": 1,
  "lfs": 1,
  "freeKb": 19420,
  "sd": 1,
  "sdMb": 30436,
  "memos": 4,
  "q": 1
}
```

`q` is the count of unsynced offline voice memos waiting in the LittleFS spool.

### Voice Memo & Ask Coach Uplink (`v0.4.0`)

When linked and idle, the Charm offers the oldest unsynced memo from its LittleFS spool over `TX 7a4c0004`:

1. **Offer (Charm -> Phone JSON):**
   ```json
   { "t": "memo_start", "id": 14, "ord": 5, "mode": "memo", "tag": "snow", "dur": 12400, "bytes": 99200, "crc": 305419896 }
   ```
   `mode` is `"memo"` (Run Logger voice lap) or `"coach"` (offline Ask Coach question). `tag` is `"none"`, `"snow"`, `"carve"`, `"gear"`, or `"line"`. `crc` is IEEE 802.3 CRC-32 over the raw `16 kHz` 4-bit IMA-ADPCM payload.
2. **Pull (Phone -> Charm JSON):** `{ "t": "memo_pull", "id": 14 }`.
3. **Binary ADPCM Notify Frames (Charm -> Phone on `TX 7a4c0004`, paced `12 ms` apart):**
   ```
   [0xAE, seq_lo, seq_hi, ...ima_adpcm_bytes]
   ```
   Because every JSON notification begins with `{` (`0x7B`), magic byte `0xAE` unambiguously separates binary uplink audio chunks from JSON events.
4. **End & Verify (Charm -> Phone JSON):** `{ "t": "memo_end", "id": 14, "crc": 305419896 }`.
5. **Acknowledge (Phone -> Charm JSON):** `{ "t": "memo_ack", "id": 14, "ok": 1 }` marks memo `14` synced in LittleFS (while retaining local replay and MicroSD `.wav` mirror). On `ok: 0` or disconnect, the Charm keeps it queued and retries automatically.

### `coach_tap` (1-Tap Offline Ask Coach shortcut, `v0.4.0`)

```json
{ "t": "coach_tap", "topic": "compare" }
```

Supported `topic` values: `"compare"` (`VS PREV`), `"edges"` (`EDGES`), `"day"` (`DAY BEST`). The phone computes the answer locally from live/recent `RunReportV1` stats, sends `{ "t": "coach_txt", ... }`, and streams the spoken reply over `Audio 7a4c0003` (`[0xAD, flags, ...adpcm]`).

### `net` (Bidirectional Offline / Online Coach voice mode sync, `v0.4.0`)

```json
{ "t": "net", "on": 0 }
```

Emitted on boot, on `ping`, and whenever the rider taps the Pane 4 `OFFLINE` / `ONLINE` toggle on the Charm. Sent from Phone -> Charm when toggled in the companion screen. Kept as an 18-byte message separate from `hello` so `hello` stays `<= 241` bytes under a 247-byte ATT MTU (`244`-byte payload cap).
