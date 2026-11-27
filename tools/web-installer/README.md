# Web installer

`index.html` installs inkdesk from Chrome or Edge on a computer, over USB,
with [esptool-js](https://github.com/espressif/esptool-js) 0.7.1 (Web
Serial; it supports the ESP32-S31). Nothing to install on the computer.
dpReader and DuoReader install the same way (idea from their public pages).

What the page does:

1. **Connect**: asks for the serial port, resets the reader into its ROM
   loader and checks the chip is an ESP32-S31.
2. **Back up**: reads the whole 16 MB flash into a file
   (`metalio-e-ink4-plus-backup-<date>.bin`), with the vendor firmware,
   settings and the display calibration. Do this before the first install.
3. **Install**:
   - *Update* writes `inkdesk.bin` at 0x20000 (ota_0) only. Settings and
     reading positions stay. Same as `tools/flash/flash.ps1`.
   - *Full* writes the bootloader (0x2000), the partition table (0x8000),
     blank NVS with the initial otadata (0x9000-0x11000) and the app. Same as
     `flash.ps1 -Full`.
4. **Restore**: writes a 16 MB backup back at 0 (to return to the vendor
   firmware, for example).

## Serving it

Web Serial only works on `https://` or `http://localhost`.

```
bash tools/web-installer/pack.sh                          # the current build into firmware/ (not in git)
python3 -m http.server -d tools/web-installer 8000        # then open http://localhost:8000
```

Without `firmware/manifest.json` the page asks for the `.bin` files instead
(from `build/`). For a public page, publish the folder with `firmware/`
(GitHub Pages, for example).

## Not tested yet

Written against the esptool-js 0.7.1 API and not yet run against the
device. If the reader does not enter the loader, hold BOOT while plugging
the cable in and connect again.
