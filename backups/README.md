# Flash Backups (Private, Gitignored)

Always back up your board's factory flash **before** writing custom firmware. That habit comes straight from Paul O'Brien's (`@paulobrien` / MoDaCo) `flash_muse.py` safety workflow.

All `.bin` dumps and local backup logs (`LAST-BACKUP.local.md`) are gitignored so unit-specific keys, pairing data, and MAC addresses are never committed.

## Back up via Python CLI

```bash
python tools/backup_flash.py --port auto
```

Or use the one-click Chrome WebSerial flasher (`flasher/`), which saves a verified 4 MB backup in your browser before erasing or writing flash.

## Restore factory firmware

1. Restore your own snapshot:
   ```bash
   esptool --port <YOUR_PORT> --baud 460800 write-flash 0x0 backups/factory-4mb-backup.bin
   ```
2. Or download official Waveshare factory binaries:
   - 2.06": https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.06/tree/main/firmware
   - 1.8": https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.8/tree/main/firmware
   - 1.75C: https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75C/tree/main/firmware
