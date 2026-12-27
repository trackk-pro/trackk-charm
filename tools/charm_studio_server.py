#!/usr/bin/env python3
"""Local HTTP preview & live USB controller for Trackk 'The Charm' on port 8791."""
from __future__ import annotations

import argparse
import glob
import json
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import serial

ROOT = Path(__file__).resolve().parent.parent
PREVIEW_HTML = ROOT / "preview" / "index.html"
SERIAL_LOCK = threading.Lock()
USB_PORT = "/dev/cu.usbmodem101"
_SER: serial.Serial | None = None
_SER_PORT: str | None = None


def resolve_port() -> str | None:
    if Path(USB_PORT).exists():
        return USB_PORT
    matches = sorted(glob.glob("/dev/cu.usbmodem*"))
    return matches[0] if matches else None


def _close_serial() -> None:
    global _SER, _SER_PORT
    if _SER is not None:
        try:
            _SER.close()
        except Exception:
            pass
    _SER = None
    _SER_PORT = None


def _ensure_serial() -> tuple[serial.Serial, bool]:
    global _SER, _SER_PORT
    port = resolve_port()
    if not port:
        _close_serial()
        raise FileNotFoundError("USB unplugged (no /dev/cu.usbmodem* found)")
    if _SER is not None and _SER.is_open and _SER_PORT == port:
        return _SER, False
    _close_serial()
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = 115200
    ser.timeout = 0.15
    ser.dtr = True
    ser.rts = False
    ser.open()
    _SER = ser
    _SER_PORT = port
    return ser, True


def usb_send(payload: dict, wait_s: float = 0.9) -> dict:
    with SERIAL_LOCK:
        try:
            ser, freshly_opened = _ensure_serial()
            if freshly_opened:
                time.sleep(0.18)
            ser.reset_input_buffer()
            raw = (json.dumps(payload, separators=(",", ":")) + "\n").encode("utf-8")
            ser.write(raw)
            ser.flush()
            lines: list[str] = []
            retried = False
            deadline = time.time() + wait_s
            retry_at = time.time() + 0.45
            while time.time() < deadline:
                line = ser.readline().decode("utf-8", errors="ignore").strip()
                if line:
                    lines.append(line)
                    if line.startswith("{"):
                        try:
                            parsed = json.loads(line)
                            return {"ok": True, "port": _SER_PORT, "reply": parsed, "lines": lines}
                        except json.JSONDecodeError:
                            pass
                elif not retried and time.time() >= retry_at:
                    retried = True
                    ser.write(b"\n" + raw)
                    ser.flush()
            return {"ok": True, "port": _SER_PORT, "reply": None, "lines": lines}
        except Exception as exc:
            _close_serial()
            return {"ok": False, "error": str(exc)}


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt: str, *args: object) -> None:
        pass

    def _json(self, code: int, body: dict) -> None:
        raw = json.dumps(body).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)

    def do_GET(self) -> None:
        path = self.path.split("?", 1)[0]
        if path in ("/", "/index.html"):
            html = PREVIEW_HTML.read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(html)))
            self.end_headers()
            self.wfile.write(html)
            return
        if path == "/api/ping":
            self._json(200, usb_send({"t": "ping"}, wait_s=1.2))
            return
        self._json(404, {"error": "not found"})

    def do_POST(self) -> None:
        path = self.path.split("?", 1)[0]
        if path == "/api/send":
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length)
            try:
                payload = json.loads(raw.decode("utf-8"))
            except Exception as exc:
                self._json(400, {"ok": False, "error": str(exc)})
                return
            self._json(200, usb_send(payload, wait_s=1.0))
            return
        self._json(404, {"error": "not found"})


def main() -> int:
    global USB_PORT
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=8791)
    parser.add_argument("--usb", default="/dev/cu.usbmodem101")
    args = parser.parse_args()
    USB_PORT = args.usb
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    print(f"The Charm Studio listening on http://127.0.0.1:{args.port}/ (USB {USB_PORT})", flush=True)
    server.serve_forever()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
