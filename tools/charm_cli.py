#!/usr/bin/env python3
"""Cross-platform USB Serial CLI for talking to Trackk 'The Charm'."""
from __future__ import annotations

import argparse
import glob
import json
import sys
import time
from pathlib import Path
import serial

DEMO_TREMBLANT = {
    "t": "run",
    "ord": 7,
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
    "trk": [
        520, 30, 22, 420, 75, 31, 610, 120, 39, 360, 170, 46,
        660, 220, 52, 330, 270, 56, 690, 320, 61, 310, 375, 65,
        710, 430, 68, 330, 485, 68, 680, 535, 64, 360, 585, 60,
        650, 635, 58, 380, 685, 55, 630, 735, 52, 410, 780, 48,
        600, 825, 45, 440, 865, 41, 570, 900, 36, 480, 930, 30,
        530, 955, 24, 505, 975, 18, 500, 988, 12, 500, 995, 6,
    ],
    "kinds": "THTHTHTHTHTHTHTHTHTHthTHTHTH",
    "loads": [
        11, 12, 14, 13, 16, 15, 18, 17, 20, 19, 21, 20, 19, 18,
        18, 17, 17, 16, 16, 15, 13, 12, 16, 15, 15, 14, 12, 10,
    ],
}


def resolve_port(preferred: str) -> str:
    if preferred and preferred != "auto" and Path(preferred).exists():
        return preferred
    try:
        from serial.tools import list_ports

        ports = list(list_ports.comports())
        for p in ports:
            if p.vid == 0x303A:
                return p.device
        for p in ports:
            if any(tok in p.device.lower() for tok in ("usbmodem", "ttyacm", "com")):
                return p.device
    except Exception:
        pass
    for pattern in ("/dev/cu.usbmodem*", "/dev/ttyACM*"):
        matches = sorted(glob.glob(pattern))
        if matches:
            return matches[0]
    raise RuntimeError("No ESP32-S3 USB serial port detected. Pass --port explicitly.")


def send_and_read(port: str, payload: dict, wait_s: float = 2.0) -> list[dict]:
    msgs: list[dict] = []
    actual_port = resolve_port(port)
    ser = serial.Serial()
    ser.port = actual_port
    ser.baudrate = 115200
    ser.timeout = 0.2
    ser.dtr = True
    ser.rts = False
    ser.open()
    with ser:
        time.sleep(0.15)
        ser.reset_input_buffer()
        line = (json.dumps(payload, separators=(",", ":")) + "\n").encode("utf-8")
        ser.write(line)
        ser.flush()
        retried = False
        deadline = time.time() + wait_s
        retry_at = time.time() + 0.6
        while time.time() < deadline:
            raw = ser.readline().decode("utf-8", errors="ignore").strip()
            if not raw:
                if not retried and not msgs and time.time() >= retry_at:
                    retried = True
                    ser.write(b"\n" + line)
                    ser.flush()
                continue
            print(f"<-- {raw}")
            if raw.startswith("{"):
                try:
                    msgs.append(json.loads(raw))
                except json.JSONDecodeError:
                    pass
    return msgs


def main() -> int:
    parser = argparse.ArgumentParser(description="Control & verify Trackk Charm over USB serial.")
    parser.add_argument("--port", default="auto", help="Serial port or 'auto' to detect Espressif USB.")
    parser.add_argument("--verify", action="store_true", help="Ping Charm and verify all hardware subsystems.")
    parser.add_argument("--pmu", action="store_true", help="Read live AXP2101 PMU charging and voltage telemetry.")
    parser.add_argument("--monitor-power", type=int, default=0, help="Monitor AXP2101 voltage/charge every 10s for N seconds.")
    parser.add_argument("--demo-tremblant", action="store_true", help="Push Mont-Tremblant Flying Mile demo run.")
    parser.add_argument("--speak", action="store_true", help="Make the Charm speak the run.")
    parser.add_argument("--page", type=int, default=None, help="Switch Charm screen (0..3).")
    args = parser.parse_args()

    if args.pmu:
        msgs = send_and_read(args.port, {"t": "pmu"}, wait_s=2.0)
        pmu = next((m for m in msgs if m.get("t") == "pmu"), None)
        if not pmu:
            print("FAIL: No PMU telemetry response.", file=sys.stderr)
            return 1
        print("PMU:", json.dumps(pmu))
        return 0

    if args.monitor_power > 0:
        samples: list[dict] = []
        end_at = time.time() + args.monitor_power
        sample_idx = 0
        while True:
            msgs = send_and_read(args.port, {"t": "pmu"}, wait_s=2.0)
            pmu = next((m for m in msgs if m.get("t") == "pmu"), None)
            ts = time.strftime("%H:%M:%S")
            if pmu:
                samples.append(pmu)
                print(
                    f"[{ts}] #{sample_idx} bat={pmu.get('bat')}% "
                    f"vbat={pmu.get('vbat')}mV vbus={pmu.get('vbus')}mV vsys={pmu.get('vsys')}mV "
                    f"chg={pmu.get('chg')} st={pmu.get('st')} conn={pmu.get('conn')} "
                    f"usb={pmu.get('usb')} ichg={pmu.get('ichg')}mA",
                    flush=True,
                )
            else:
                print(f"[{ts}] #{sample_idx} NO_PMU_REPLY", flush=True)
            sample_idx += 1
            remaining = end_at - time.time()
            if remaining <= 0:
                break
            time.sleep(min(10.0, remaining))
        if len(samples) >= 2:
            dv = int(samples[-1].get("vbat", 0)) - int(samples[0].get("vbat", 0))
            db = int(samples[-1].get("bat", 0)) - int(samples[0].get("bat", 0))
            print(
                f"SUMMARY: {len(samples)} samples | vbat {samples[0].get('vbat')}mV -> "
                f"{samples[-1].get('vbat')}mV (delta {dv:+d}mV) | bat {samples[0].get('bat')}% -> "
                f"{samples[-1].get('bat')}% (delta {db:+d}%)",
                flush=True,
            )
            return 0
        return 1

    if args.verify:
        msgs = send_and_read(args.port, {"t": "ping"}, wait_s=2.5)
        hello = next((m for m in msgs if m.get("t") == "hello"), None)
        if not hello:
            print("FAIL: No hello handshake from Charm.", file=sys.stderr)
            return 1
        print("Verified Charm hello:", json.dumps(hello))
        required = ("pmu", "disp", "touch", "imu", "audio", "ble")
        failed = [k for k in required if not hello.get(k)]
        if failed:
            print(f"WARN: Subsystems reported 0: {failed}", file=sys.stderr)
            return 2
        return 0

    if args.demo_tremblant:
        payload = dict(DEMO_TREMBLANT)
        payload["speak"] = 1 if args.speak else 0
        send_and_read(args.port, payload, wait_s=1.5)
        return 0

    if args.page is not None:
        send_and_read(args.port, {"t": "page", "p": args.page}, wait_s=0.6)
        return 0

    if args.speak:
        send_and_read(args.port, {"t": "say"}, wait_s=0.8)
        return 0

    send_and_read(args.port, {"t": "ping"}, wait_s=1.5)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
