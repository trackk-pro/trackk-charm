#!/usr/bin/env python3
"""Package compiled PlatformIO firmware images for the Chrome WebSerial flasher.

Reads `.pio/build/<env>/{bootloader,partitions,firmware}.bin` plus Arduino's
`boot_app0.bin`, copies them under `flasher/firmware/<board_id>/`, computes
SHA-256 digests, and writes `flasher/firmware/manifest.json`.
"""
from __future__ import annotations

import hashlib
import json
import re
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD_DIR = ROOT / ".pio" / "build"
OUT_DIR = ROOT / "flasher" / "firmware"

TARGETS = [
    {
        "env": "waveshare_206",
        "id": "waveshare-s3-amoled-206",
        "name": "Waveshare AMOLED 2.06\"",
        "detail": "410 × 502 rect · CO5300 · FT3168 · 32 MB flash",
        "shape": "rect",
        "width": 410,
        "height": 502,
        "flash_mb": 32,
        "status": "verified",
        "status_label": "Verified on hardware",
        "marking": "My board is the rectangular Waveshare ESP32-S3-Touch-AMOLED-2.06.",
    },
    {
        "env": "waveshare_18",
        "id": "waveshare-s3-amoled-18",
        "name": "Waveshare AMOLED 1.8\"",
        "detail": "368 × 448 rect · SH8601 (V1) · FT3168 · 16 MB flash",
        "shape": "rect",
        "width": 368,
        "height": 448,
        "flash_mb": 16,
        "status": "beta",
        "status_label": "Community beta",
        "marking": "My board is the rectangular Waveshare ESP32-S3-Touch-AMOLED-1.8 V1.",
    },
    {
        "env": "waveshare_175c",
        "id": "waveshare-s3-amoled-175c",
        "name": "Waveshare AMOLED 1.75C",
        "detail": "466 × 466 round · CO5300 · CST9217 · 32 MB flash",
        "shape": "round",
        "width": 466,
        "height": 466,
        "flash_mb": 32,
        "status": "beta",
        "status_label": "Community beta",
        "marking": "My board is the round Waveshare ESP32-S3-Touch-AMOLED-1.75C.",
    },
]


def read_fw_version() -> str:
    cfg = (ROOT / "src" / "charm_config.h").read_text(encoding="utf-8")
    m = re.search(r'#define\s+CHARM_FW_VERSION\s+"([^"]+)"', cfg)
    return m.group(1) if m else "0.0.0"


def find_boot_app0() -> Path:
    candidates = [
        Path.home() / ".platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin",
    ]
    for c in candidates:
        if c.exists():
            return c
    found = list((Path.home() / ".platformio").rglob("boot_app0.bin"))
    if found:
        return found[0]
    raise FileNotFoundError("Could not locate boot_app0.bin under ~/.platformio.")


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> int:
    fw_version = read_fw_version()
    boot_app0 = find_boot_app0()
    if OUT_DIR.exists():
        shutil.rmtree(OUT_DIR)
    OUT_DIR.mkdir(parents=True, exist_ok=True)

    boards_out = []
    for target in TARGETS:
        src_dir = BUILD_DIR / target["env"]
        required = [
            (0x0, "bootloader.bin", src_dir / "bootloader.bin"),
            (0x8000, "partitions.bin", src_dir / "partitions.bin"),
            (0xE000, "boot_app0.bin", boot_app0),
            (0x10000, "firmware.bin", src_dir / "firmware.bin"),
        ]
        missing = [str(p) for _, _, p in required if not p.exists()]
        if missing:
            raise FileNotFoundError(f"Missing build artifacts for {target['env']}: {missing}")

        dst_dir = OUT_DIR / target["id"]
        dst_dir.mkdir(parents=True, exist_ok=True)

        parts = []
        for offset, filename, src_path in required:
            dst_path = dst_dir / filename
            shutil.copy2(src_path, dst_path)
            parts.append({
                "offset": offset,
                "path": f"firmware/{target['id']}/{filename}",
                "size": dst_path.stat().st_size,
                "sha256": sha256_file(dst_path),
            })

        entry = {k: v for k, v in target.items() if k != "env"}
        entry["fw_version"] = fw_version
        entry["parts"] = parts
        boards_out.append(entry)

    manifest = {
        "name": "Trackk — The Charm",
        "fw_version": fw_version,
        "protocol_version": 1,
        "service_uuid": "7a4c0001-b5a3-f393-e0a9-e50e24dcca9e",
        "boards": boards_out,
    }
    manifest_path = OUT_DIR / "manifest.json"
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    total_mb = sum(p["size"] for b in boards_out for p in b["parts"]) / (1024 * 1024)
    print(f"Packaged {len(boards_out)} boards (v{fw_version}, {total_mb:.2f} MB total) -> {manifest_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
