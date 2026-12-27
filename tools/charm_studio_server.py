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


def resolve_port() -> str:
    if Path(USB_PORT).exists():
        return USB_PORT
    matches = sorted(glob.glob("/dev/cu.usbmodem*"))
    return matches[0] if matches else USB_PORT


def usb_send(payload: dict, wait_s: float = 0.8) -> dict:
    with SERIAL_LOCK:
        try:
            ser = serial.Serial()
            ser.port = resolve_port()
            ser.baudrate = 115200
            ser.timeout = 0.15
            ser.dtr = False
            ser.rts = False
            ser.open()
            with ser:
                time.sleep(0.05)
                ser.reset_input_buffer()
                raw = (json.dumps(payload, separators=(",", ":")) + "\n").encode("utf-8")
                ser.write(raw)
                ser.flush()
                lines: list[str] = []
                deadline = time.time() + wait_s
                while time.time() < deadline:
                    line = ser.readline().decode("utf-8", errors="ignore").strip()
                    if line:
                        lines.append(line)
                        if line.startswith("{"):
                            try:
                                parsed = json.loads(line)
                                return {"ok": True, "reply": parsed, "lines": lines}
                            except json.JSONDecodeError:
                                pass
                return {"ok": True, "reply": None, "lines": lines}
        except Exception as exc:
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
            self._json(200, usb_send(payload, wait_s=0.9))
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
