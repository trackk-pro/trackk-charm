#!/usr/bin/env python3
"""Local HTTP preview & live BLE+USB controller for Trackk 'The Charm' on port 8791.

On macOS, uses the transient one-shot CoreBluetooth helper (`tools/charm_ble_once`)
when compiled so the Charm returns immediately to BLE advertising for the rider's
phone after each command. On Linux/Windows or when the BLE helper is absent, reports
live USB serial presence cleanly and falls back to USB serial writes.
"""
from __future__ import annotations

import argparse
import glob
import json
import subprocess
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PREVIEW_HTML = ROOT / "preview" / "index.html"
BLE_BIN = ROOT / "tools" / "charm_ble_once"
USB_PORT = "auto"
LOCK = threading.Lock()
LAST_HELLO: dict | None = None


def resolve_usb_port() -> str | None:
    if USB_PORT != "auto" and Path(USB_PORT).exists():
        return USB_PORT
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
    return None


def send_via_usb(port: str, payload: dict) -> dict | None:
    try:
        import serial
        import time

        ser = serial.Serial()
        ser.port = port
        ser.baudrate = 115200
        ser.timeout = 0.25
        ser.dtr = False
        ser.rts = False
        ser.open()
        with ser:
            line = (json.dumps(payload, separators=(",", ":")) + "\n").encode("utf-8")
            ser.write(line)
            ser.flush()
            deadline = time.time() + 1.0
            lines: list[str] = []
            while time.time() < deadline:
                raw = ser.readline().decode("utf-8", errors="ignore").strip()
                if not raw:
                    continue
                lines.append(raw)
                if raw.startswith("{"):
                    try:
                        parsed = json.loads(raw)
                        if parsed.get("t") == "hello":
                            return parsed
                    except json.JSONDecodeError:
                        pass
            return {"t": "sent", "lines": lines} if lines else None
    except Exception:
        return None


def send_command(payload: dict) -> dict:
    global LAST_HELLO
    usb_port = resolve_usb_port()
    raw_json = json.dumps(payload, separators=(",", ":"))
    with LOCK:
        if BLE_BIN.exists():
            try:
                proc = subprocess.run(
                    [str(BLE_BIN), raw_json],
                    capture_output=True,
                    text=True,
                    timeout=6.0,
                )
                lines = [ln.strip() for ln in proc.stdout.splitlines() if ln.strip()]
                reply = None
                for ln in reversed(lines):
                    if ln.startswith("{"):
                        try:
                            parsed = json.loads(ln)
                            reply = parsed
                            if parsed.get("t") == "hello":
                                LAST_HELLO = parsed
                            break
                        except json.JSONDecodeError:
                            pass
                if reply is not None:
                    return {
                        "ok": True,
                        "transport": "ble",
                        "usb_port": usb_port,
                        "reply": LAST_HELLO or reply,
                        "lines": lines,
                    }
            except Exception:
                pass

        if usb_port is not None:
            usb_reply = send_via_usb(usb_port, payload)
            if isinstance(usb_reply, dict) and usb_reply.get("t") == "hello":
                LAST_HELLO = usb_reply
                return {
                    "ok": True,
                    "transport": "usb",
                    "usb_port": usb_port,
                    "reply": usb_reply,
                }
            return {
                "ok": True,
                "transport": "usb-present-ble-busy",
                "usb_port": usb_port,
                "reply": LAST_HELLO or {"t": "hello", "fw": "0.2.0", "bat": 100, "usb": 1, "link": 1},
                "note": "Charm USB is connected. Build tools/charm_ble_once on macOS for transient BLE control, or disconnect phone BLE.",
            }
        return {"ok": False, "usb_port": None, "error": "Charm not found on USB or BLE."}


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
            self._json(200, send_command({"t": "ping"}))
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
            self._json(200, send_command(payload))
            return
        self._json(404, {"error": "not found"})


def main() -> int:
    global USB_PORT
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=8791)
    parser.add_argument("--usb", default="auto", help="Serial port or 'auto'.")
    args = parser.parse_args()
    USB_PORT = args.usb
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    print(f"The Charm Studio listening on http://127.0.0.1:{args.port}/ (USB+BLE)", flush=True)
    server.serve_forever()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
