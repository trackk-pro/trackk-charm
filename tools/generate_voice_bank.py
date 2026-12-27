#!/usr/bin/env python3
"""Generate an on-device 16 kHz 4-bit IMA-ADPCM snowboard coach voice bank.

Uses macOS `say` + `ffmpeg` speech shaping (high-pass + dynamic leveling tuned for
miniature wearable speakers like the Waveshare ES8311/NS4150B), then encodes every
clip to compact 4-bit IMA-ADPCM (~8 KB/s) in `include/voice_bank.h`.

Pass `--voice`, `--rate`, or `--phrases assets/voice/phrases.json` to localize or
swap voices for EN, FR, or ZH voice banks.
"""
from __future__ import annotations

import argparse
import json
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT_HEADER = ROOT / "include" / "voice_bank.h"
DEFAULT_PHRASES = ROOT / "assets" / "voice" / "phrases.json"
SAMPLE_RATE = 16000
DEFAULT_VOICE = "Samantha"
DEFAULT_RATE_WPM = "194"

INDEX_TABLE = [
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8,
]

STEP_TABLE = [
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
    19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
    337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
]

DEFAULT_CLIPS: list[tuple[str, str]] = [
    ("V_0", "zero"),
    ("V_1", "one"),
    ("V_2", "two"),
    ("V_3", "three"),
    ("V_4", "four"),
    ("V_5", "five"),
    ("V_6", "six"),
    ("V_7", "seven"),
    ("V_8", "eight"),
    ("V_9", "nine"),
    ("V_10", "ten"),
    ("V_11", "eleven"),
    ("V_12", "twelve"),
    ("V_13", "thirteen"),
    ("V_14", "fourteen"),
    ("V_15", "fifteen"),
    ("V_16", "sixteen"),
    ("V_17", "seventeen"),
    ("V_18", "eighteen"),
    ("V_19", "nineteen"),
    ("V_20", "twenty"),
    ("V_30", "thirty"),
    ("V_40", "forty"),
    ("V_50", "fifty"),
    ("V_60", "sixty"),
    ("V_70", "seventy"),
    ("V_80", "eighty"),
    ("V_90", "ninety"),
    ("V_HUNDRED", "hundred"),
    ("V_POINT", "point"),
    ("V_READY", "Trackk Charm ready."),
    ("V_PAUL", "Shoutout to Paul O'Brien."),
    ("V_RUN", "Run"),
    ("V_TOP_SPEED", "Top speed"),
    ("V_KMH", "kilometers an hour."),
    ("V_MPH", "miles per hour."),
    ("V_TURNS", "turns."),
    ("V_TOE", "toe side."),
    ("V_HEEL", "heel side."),
    ("V_SWITCH", "switch."),
    ("V_VERTICAL", "Vertical"),
    ("V_METERS", "meters."),
    ("V_FEET", "feet."),
    ("V_PEAK_LOAD", "Peak load"),
    ("V_G", "G."),
    ("V_MACH", "Mach chicken!"),
    ("V_LOCKED_IN", "Locked in on edge."),
    ("V_DRIVE_HEEL", "Drive that heel edge earlier."),
    ("V_PRESS_TOE", "Press your shins into toe entry."),
    ("V_SMOOTH", "Smooth rhythm down the hill."),
    ("V_REC_LIVE", "Recording live."),
    ("V_PAUSED", "Ride paused."),
    ("V_RUN_SEALED", "Run sealed."),
]


def load_clips(phrases_path: Path | None) -> list[tuple[str, str]]:
    if phrases_path and phrases_path.exists():
        raw = json.loads(phrases_path.read_text(encoding="utf-8"))
        return [(str(item["id"]), str(item["text"])) for item in raw]
    return DEFAULT_CLIPS


def encode_ima_adpcm(samples: list[int]) -> bytes:
    predictor = 0
    step_idx = 0
    out = bytearray()
    nibble_buf = 0
    high_nibble = False

    for sample in samples:
        step = STEP_TABLE[step_idx]
        diff = sample - predictor
        code = 0
        if diff < 0:
            code = 8
            diff = -diff
        mask = 4
        temp_step = step
        for _ in range(3):
            if diff >= temp_step:
                code |= mask
                diff -= temp_step
            temp_step >>= 1
            mask >>= 1

        delta = step >> 3
        if code & 4:
            delta += step
        if code & 2:
            delta += step >> 1
        if code & 1:
            delta += step >> 2
        if code & 8:
            predictor -= delta
        else:
            predictor += delta
        if predictor > 32767:
            predictor = 32767
        elif predictor < -32768:
            predictor = -32768

        step_idx += INDEX_TABLE[code]
        if step_idx < 0:
            step_idx = 0
        elif step_idx > 88:
            step_idx = 88

        if not high_nibble:
            nibble_buf = code & 0x0F
            high_nibble = True
        else:
            out.append(nibble_buf | ((code & 0x0F) << 4))
            high_nibble = False

    if high_nibble:
        out.append(nibble_buf)
    return bytes(out)


def find_bin(name: str, fallback: str) -> str:
    return shutil.which(name) or fallback


def synth_clip(text: str, tmpdir: Path, slug: str, voice: str, rate: str) -> tuple[bytes, int]:
    aiff = tmpdir / f"{slug}.aiff"
    raw = tmpdir / f"{slug}.pcm"
    say_bin = find_bin("say", "/usr/bin/say")
    ffmpeg_bin = find_bin("ffmpeg", "/opt/homebrew/bin/ffmpeg")
    subprocess.run(
        [say_bin, "-v", voice, "-r", rate, "-o", str(aiff), text],
        check=True,
    )
    af = (
        "highpass=f=150,lowpass=f=6800,"
        "silenceremove=start_periods=1:start_silence=0.015:start_threshold=-42dB,"
        "areverse,silenceremove=start_periods=1:start_silence=0.02:start_threshold=-42dB,areverse,"
        "acompressor=threshold=-16dB:ratio=3:attack=5:release=60:makeup=4dB,"
        "alimiter=limit=0.92"
    )
    subprocess.run(
        [
            ffmpeg_bin,
            "-y",
            "-v",
            "error",
            "-i",
            str(aiff),
            "-af",
            af,
            "-ac",
            "1",
            "-ar",
            str(SAMPLE_RATE),
            "-f",
            "s16le",
            str(raw),
        ],
        check=True,
    )
    pcm = raw.read_bytes()
    n = len(pcm) // 2
    samples = list(struct.unpack(f"<{n}h", pcm))
    adpcm = encode_ima_adpcm(samples)
    return adpcm, n


def main() -> int:
    parser = argparse.ArgumentParser(description="Rebuild include/voice_bank.h IMA-ADPCM clips.")
    parser.add_argument("--voice", default=DEFAULT_VOICE, help="macOS say voice name (e.g. Samantha, Thomas, Tingting).")
    parser.add_argument("--rate", default=DEFAULT_RATE_WPM, help="Speech rate in words per minute.")
    parser.add_argument("--phrases", type=Path, default=DEFAULT_PHRASES, help="JSON file of {id, text} entries.")
    parser.add_argument("--out", type=Path, default=OUT_HEADER, help="Output header path.")
    args = parser.parse_args()

    clips = load_clips(args.phrases)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    total_bytes = 0
    total_samples = 0
    entries: list[tuple[str, bytes, int, str]] = []

    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        for clip_id, text in clips:
            data, sample_count = synth_clip(text, tmp, clip_id.lower(), args.voice, args.rate)
            entries.append((clip_id, data, sample_count, text))
            total_bytes += len(data)
            total_samples += sample_count

    lines: list[str] = [
        "#pragma once",
        "#include <stdint.h>",
        "",
        "// Auto-generated by tools/generate_voice_bank.py (16 kHz mono 4-bit IMA-ADPCM).",
        f"// Clips: {len(entries)}, Total Flash: {total_bytes:,} bytes ({total_samples / SAMPLE_RATE:.1f} s audio).",
        f"#define VOICE_BANK_SAMPLE_RATE {SAMPLE_RATE}",
        "",
        "enum VoiceClipId : uint8_t {",
    ]
    for clip_id, _, _, text in entries:
        lines.append(f"  {clip_id}, // {text}")
    lines.append("  V_COUNT")
    lines.append("};")
    lines.append("")
    lines.append("struct VoiceClipDef {")
    lines.append("  const uint8_t* data;")
    lines.append("  uint32_t byteLen;")
    lines.append("  uint32_t sampleCount;")
    lines.append("};")
    lines.append("")

    for clip_id, data, _, _ in entries:
        lines.append(f"static const uint8_t kClip_{clip_id}[] = {{")
        for i in range(0, len(data), 16):
            chunk = ", ".join(f"0x{b:02X}" for b in data[i : i + 16])
            lines.append(f"  {chunk},")
        lines.append("};")
        lines.append("")

    lines.append("static const VoiceClipDef kVoiceBank[V_COUNT] = {")
    for clip_id, data, sample_count, _ in entries:
        lines.append(f"  {{ kClip_{clip_id}, {len(data)}u, {sample_count}u }},")
    lines.append("};")
    lines.append("")

    args.out.write_text("\n".join(lines), encoding="utf-8")
    print(
        f"Wrote {args.out} ({len(entries)} clips, {total_bytes:,} bytes, "
        f"{total_samples / SAMPLE_RATE:.1f}s of 16 kHz IMA-ADPCM audio)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
