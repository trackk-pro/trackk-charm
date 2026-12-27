# ESP32-S3-Touch-AMOLED-2.06 Flash Backup

- Captured: `2026-12-27T20:29:40.618463+00:00`
- Port: `/dev/cu.usbmodem101`
- File: `factory-4mb-backup.bin` (`4,194,304` bytes, `0x000000..0x400000`, gitignored)
- SHA-256: `1551a1318504d6c92daf08da8cb90a968bcde8c9cc42fb38c40365af55edc4cc`

## Chip & Flash Info

```
esptool v5.7.0
Serial port /dev/cu.usbmodem101:
Connecting...
Detecting chip type... ESP32-S3
Connected to ESP32-S3 on /dev/cu.usbmodem101:
Chip type:          ESP32-S3 (QFN56) (revision v0.2)
Features:           Wi-Fi, BT 5 (LE), Dual Core + LP Core, 240MHz, Embedded PSRAM 8MB (AP_3v3)
Crystal frequency:  40MHz
USB mode:           USB-Serial/JTAG
MAC:                1c:db:d4:7a:f8:b4

Uploading stub flasher...
Running stub flasher...
Stub flasher running.

Flash Memory Information:
=========================
Manufacturer: c8
Device: 4019
Detected flash size: 32MB
Flash type set in eFuse: quad (4 data lines)
Flash voltage set by eFuse: 3.3V

Hard resetting via RTS pin...
```

## Restoring

1. Restore local 4 MB snapshot:
   `.venv/bin/esptool --port /dev/cu.usbmodem101 --baud 460800 write-flash 0x0 backups/factory-4mb-backup.bin`
2. Or restore Waveshare's full official factory firmware (`FactoryOnly`):
   https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.06/tree/main/firmware
