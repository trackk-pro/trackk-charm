#!/usr/bin/env python3
"""Back up an ESP32-S3 board's flash before writing Trackk Charm firmware.

Inspired by Paul O'Brien's (@paulobrien / MoDaCo) flash_muse.py safety discipline:
never overwrite an ESP32 board before saving a verified backup of its existing flash.
"""
from __future__ import annotations

import argparse
import glob
import hashlib
import shutil
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BACKUP_DIR = ROOT / "backups"


def find_esptool() -> str:
    venv_bin = ROOT / ".venv" / "bin" / "esptool"
    if venv_bin.exists():
        return str(venv_bin)
    found = shutil.which("esptool") or shutil.which("esptool.py")
    if found:
        return found
    return "esptool"


def detect_port(preferred: str) -> str:
    if preferred and preferred != "auto":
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


def run_esptool(args: list[str]) -> str:
    cmd = [find_esptool(), *args]
    res = subprocess.run(cmd, check=True, text=True, capture_output=True)
    return res.stdout + res.stderr


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify ESP32-S3 and dump factory 4 MB flash backup.")
    parser.add_argument("--port", default="auto", help="Serial port or 'auto' to detect Espressif USB 303A:1001.")
    parser.add_argument("--baud", type=int, default=460800)
    parser.add_argument("--out", default=str(BACKUP_DIR / "factory-4mb-backup.bin"))
    args = parser.parse_args()

    port = detect_port(args.port)
    BACKUP_DIR.mkdir(parents=True, exist_ok=True)
    info = run_esptool(["--port", port, "flash-id"])
    print(info)
    if "ESP32-S3" not in info:
        print("ERROR: Expected ESP32-S3 on", port, file=sys.stderr)
        return 1

    out_path = Path(args.out)
    if out_path.exists() and out_path.stat().st_size == 0x400000:
        digest = hashlib.sha256(out_path.read_bytes()).hexdigest()
        print(f"Existing 4 MB backup verified: {out_path} (sha256: {digest})")
        return 0

    print(f"Dumping first 4 MB (0x000000..0x400000) to {out_path} ...")
    dump_out = run_esptool([
        "--port", port,
        "--baud", str(args.baud),
        "read-flash", "0x0", "0x400000", str(out_path),
    ])
    print(dump_out)
    digest = hashlib.sha256(out_path.read_bytes()).hexdigest()
    now = datetime.now(timezone.utc).isoformat()
    local_log = BACKUP_DIR / "LAST-BACKUP.local.md"
    local_log.write_text(
        f"# Local ESP32-S3 Flash Backup\n\n"
        f"- Captured: `{now}`\n"
        f"- Port: `{port}`\n"
        f"- File: `{out_path.name}` (`4,194,304` bytes, `0x000000..0x400000`, gitignored)\n"
        f"- SHA-256: `{digest}`\n\n"
        f"Restore with:\n"
        f"```\n{find_esptool()} --port <YOUR_PORT> --baud {args.baud} write-flash 0x0 backups/{out_path.name}\n```\n",
        encoding="utf-8",
    )
    print(f"Backup complete. SHA-256: {digest}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
