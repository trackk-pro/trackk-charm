#!/usr/bin/env python3
"""Back up the plugged-in Waveshare ESP32-S3-Touch-AMOLED-2.06 before flashing.

Inspired by Paul O'Brien's (@paulobrien / MoDaCo) flash_muse.py safety discipline:
never overwrite an ESP32 board before saving a verified backup of its existing flash.
"""
from __future__ import annotations

import argparse
import hashlib
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BACKUP_DIR = ROOT / "backups"
ESPTOOL = ROOT / ".venv" / "bin" / "esptool"


def run_esptool(args: list[str]) -> str:
    cmd = [str(ESPTOOL), *args]
    res = subprocess.run(cmd, check=True, text=True, capture_output=True)
    return res.stdout + res.stderr


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify ESP32-S3 and dump factory 4 MB flash backup.")
    parser.add_argument("--port", default="/dev/cu.usbmodem101")
    parser.add_argument("--baud", type=int, default=460800)
    parser.add_argument("--out", default=str(BACKUP_DIR / "factory-4mb-backup.bin"))
    args = parser.parse_args()

    BACKUP_DIR.mkdir(parents=True, exist_ok=True)
    info = run_esptool(["--port", args.port, "flash-id"])
    print(info)
    if "ESP32-S3" not in info:
        print("ERROR: Expected ESP32-S3 on", args.port, file=sys.stderr)
        return 1

    out_path = Path(args.out)
    if out_path.exists() and out_path.stat().st_size == 0x400000:
        digest = hashlib.sha256(out_path.read_bytes()).hexdigest()
        print(f"Existing 4 MB backup verified: {out_path} (sha256: {digest})")
        return 0

    print(f"Dumping first 4 MB (0x000000..0x400000) to {out_path} ...")
    dump_out = run_esptool([
        "--port", args.port,
        "--baud", str(args.baud),
        "read-flash", "0x0", "0x400000", str(out_path),
    ])
    print(dump_out)
    digest = hashlib.sha256(out_path.read_bytes()).hexdigest()
    now = datetime.now(timezone.utc).isoformat()
    readme = BACKUP_DIR / "README.md"
    readme.write_text(
        f"# ESP32-S3-Touch-AMOLED-2.06 Flash Backup\n\n"
        f"- Captured: `{now}`\n"
        f"- Port: `{args.port}`\n"
        f"- File: `{out_path.name}` (`4,194,304` bytes, `0x000000..0x400000`, gitignored)\n"
        f"- SHA-256: `{digest}`\n\n"
        f"## Chip & Flash Info\n\n```\n{info.strip()}\n```\n\n"
        f"## Restoring\n\n"
        f"1. Restore local 4 MB snapshot:\n"
        f"   `.venv/bin/esptool --port /dev/cu.usbmodem101 --baud 460800 write-flash 0x0 backups/factory-4mb-backup.bin`\n"
        f"2. Or restore Waveshare's full official factory firmware (`FactoryOnly`):\n"
        f"   https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.06/tree/main/firmware\n",
        encoding="utf-8",
    )
    print(f"Backup complete. SHA-256: {digest}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
