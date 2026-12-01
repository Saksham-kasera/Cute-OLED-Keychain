# ESP Web Tools Browser-Flasher & GitHub Pages Deployment Plan

> **Target Hardware**: ESP32-C3 Super Mini (4 MB Flash, RISC-V, USB-C native CDC/JTAG)  
> **Toolchain**: PlatformIO `espressif32 @ 6.9.0` (Arduino-ESP32 v2.0.17 / ESP-IDF v4.4.7)  
> **Goal**: Zero-install one-click USB-C flashing of both Firmware + LittleFS Web Dashboard directly from Chrome / Edge / Opera via Web Serial API.

---

## 1. Architecture Overview

Users connect their ESP32-C3 Pocket Pet Keychain via USB-C, visit the HTTPS GitHub Pages URL (`https://<user>.github.io/<repo>/`), and click **"Install Pocket Pet Firmware"**.

**ESP Web Tools** (`esp-web-tools`) runs `esptool-js` inside the browser over Web Serial and flashes (verified against [`partitions_4mb.csv`](../partitions_4mb.csv)):
1. `bootloader.bin` (`0x0000` — **Note:** ESP32-C3 bootloader starts at `0x0000`, NOT `0x1000` like classic ESP32!)
2. `partitions.bin` (`0x8000`)
3. `boot_app0.bin` (`0x00E000` — `otadata` initial boot selector; `nvs` occupies `0x009000`–`0x00DFFF`)
4. `firmware.bin` (`0x010000` — `app0` primary OTA slot, size `0x1B0000` = `1,769,472 B`; `app1` OTA slot starts at `0x1C0000`)
5. `littlefs.bin` (`0x370000` — **VERIFIED** LittleFS `spiffs` partition, size `0x090000` = **576 KB**; CI also verifies the exact offset dynamically from `partitions_4mb.csv`!)

> **Why flash `littlefs.bin` alongside `firmware.bin`?**  
> Flashing `littlefs.bin` on initial install ensures `/www/index.html` (the offline Web Dashboard Control Center) is immediately available on first boot without requiring a separate PlatformIO `uploadfs` step.

---

## 2. Repository Structure for GitHub Pages

```text
.github/
  workflows/
    release-web-flasher.yml   # Builds firmware + LittleFS and deploys to gh-pages
web-flasher/
  index.html                  # Landing page hosting <esp-web-install-button>
  manifest.template.json      # Template populated by CI with release tag & offsets
```

Published output on the `gh-pages` branch:
```text
gh-pages/
  index.html
  manifest.json
  firmware/
    bootloader.bin
    partitions.bin
    boot_app0.bin
    firmware.bin
    littlefs.bin
```

---

## 3. ESP Web Tools Manifest (`manifest.json`)

> **Important ESP32-C3 Offset Note**: ESP32-C3 ROM bootloader loads the 2nd-stage bootloader at `0x0000` (decimal `0`). All offsets below are **VERIFIED** against [`partitions_4mb.csv`](../partitions_4mb.csv) (`nvs: 0x009000`, `otadata: 0x00E000`, `app0: 0x010000`, `app1: 0x1C0000`, `littlefs: 0x370000`, size `0x090000` = 576 KB).

```json
{
  "name": "ESP32-C3 Pocket Pet Keychain",
  "version": "2.0.0",
  "home_assistant_domain": "esphome",
  "new_install_prompt_erase": true,
  "new_install_improv_wait_time": 0,
  "builds": [
    {
      "chipFamily": "ESP32-C3",
      "parts": [
        { "path": "firmware/bootloader.bin", "offset": 0 },
        { "path": "firmware/partitions.bin", "offset": 32768 },
        { "path": "firmware/boot_app0.bin",  "offset": 57344 },
        { "path": "firmware/firmware.bin",   "offset": 65536 },
        { "path": "firmware/littlefs.bin",   "offset": 3604480 }
      ]
    }
  ]
}
```

### Verified Offset Reference Table (`partitions_4mb.csv` — 4 MB Flash, Dual-OTA + 576 KB LittleFS)

| Partition / Artifact | Hex Offset | Decimal Offset | Size (Hex / Human) | Notes |
| --- | --- | --- | --- | --- |
| `bootloader.bin` | `0x0000` | `0` | — | Standard ESP32-C3 2nd-stage bootloader address |
| `partitions.bin` | `0x8000` | `32768` | `0x001000` (4 KB) | Standard ESP-IDF partition table |
| `nvs` *(runtime NVS)* | `0x009000` | `36864` | `0x005000` (20 KB) | Pet state, scores, Wi-Fi, VIP contacts (not flashed in manifest) |
| `otadata` (`boot_app0.bin`) | `0x00E000` | `57344` | `0x002000` (8 KB) | **VERIFIED** `otadata` initial boot selector |
| `app0` (`firmware.bin`) | `0x010000` | `65536` | `0x1B0000` (`1,769,472 B`) | **VERIFIED** primary OTA slot (`1,539,804 B` / `87.0%` used) |
| `app1` *(OTA slot 1)* | `0x1C0000` | `1835008` | `0x1B0000` (`1,769,472 B`) | **VERIFIED** secondary OTA slot (written by Wi-Fi OTA) |
| `littlefs` (`littlefs.bin`) | **`0x370000`** | **`3604480`** | **`0x090000` (`589,824 B` = 576 KB)** | **VERIFIED** LittleFS Web Dashboard (`data/www/index.html` + `/custom/` gallery) |

> **Alternative — Merged Single Binary**: You can also produce a single `pocket-pet-merged.bin` at offset `0` using `esptool.py --chip esp32c3 merge_bin` (useful for downloadable releases), while keeping separate `parts` in `manifest.json` so ESP Web Tools skips erased gaps and flashes 3× faster.

---

## 4. Browser Flasher Landing Page (`web-flasher/index.html`)

Host this page on GitHub Pages (HTTPS is **required** by the browser Web Serial API; `localhost` also works for local testing):

```html
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="utf-8" />
  <meta name="viewport" content="width=device-width, initial-scale=1" />
  <title>Pocket Pet Keychain — Web Flasher</title>
  <script type="module" src="https://unpkg.com/esp-web-tools@10/dist/web/install-button.js?module"></script>
  <style>
    body {
      background: #090d12; color: #e9f1fb; font-family: system-ui, sans-serif;
      max-width: 640px; margin: 40px auto; padding: 0 20px; line-height: 1.55;
    }
    .card {
      background: #111822; border: 1px solid #213042; border-radius: 14px;
      padding: 24px; margin-top: 20px;
    }
    h1 { color: #38f2d0; margin-top: 0; }
    ol { padding-left: 20px; color: #b7c8db; }
    code { background: #192433; padding: 2px 6px; border-radius: 5px; color: #38f2d0; }
    esp-web-install-button {
      --esp-tools-button-color: #38f2d0;
      --esp-tools-button-text-color: #051318;
    }
  </style>
</head>
<body>
  <h1>Pocket Pet Keychain Flasher</h1>
  <p>Flash the latest ESP32-C3 firmware and offline Web Dashboard directly from Chrome or Edge — no drivers or IDE needed.</p>

  <div class="card">
    <esp-web-install-button manifest="./manifest.json">
      <button slot="activate">Install Pocket Pet Firmware (USB-C)</button>
      <span slot="unsupported">Your browser does not support Web Serial. Please open this page in desktop Chrome, Edge, or Opera.</span>
      <span slot="not-allowed">Web Serial requires HTTPS. Ensure you are visiting the https:// GitHub Pages URL.</span>
    </esp-web-install-button>

    <h3>First-Time Flashing Steps (ESP32-C3 Super Mini)</h3>
    <ol>
      <li>Connect your ESP32-C3 Super Mini to your computer with a <strong>data-capable USB-C cable</strong>.</li>
      <li>If the port does not appear or fails to sync, enter ROM Download Mode: hold <code>BOOT</code> (GPIO9), press &amp; release <code>RST</code>, then release <code>BOOT</code>.</li>
      <li>Click <strong>Install Pocket Pet Firmware</strong> above and select <code>USB JTAG/serial debug unit</code>.</li>
      <li>Wait ~45 seconds for both Firmware and LittleFS Web Dashboard to flash, then press <code>RST</code>.</li>
      <li>After reboot, enable <strong>Web Dashboard</strong> from the keychain Settings menu to customize VIP contacts, pixel art, and Wi-Fi!</li>
    </ol>
  </div>
</body>
</html>
```

---

## 5. Automated GitHub Actions CI/CD (`.github/workflows/release-web-flasher.yml`)

This workflow automatically compiles the firmware and LittleFS image on every version tag (`v*`), extracts the exact partition offsets from `partitions_4mb.csv` (`otadata: 0x00E000`, `app0: 0x010000`, `littlefs: 0x370000`), generates `manifest.json`, and deploys to GitHub Pages:

```yaml
name: Build & Deploy Web Flasher

on:
  push:
    tags:
      - "v*"
  workflow_dispatch:

permissions:
  contents: read
  pages: write
  id-token: write

jobs:
  build:
    runs-on: ubuntu-latest
    steps:
      - name: Checkout repository
        uses: actions/checkout@v4

      - name: Set up Python
        uses: actions/setup-python@v5
        with:
          python-version: "3.11"

      - name: Install PlatformIO
        run: pip install -U platformio

      - name: Build ESP32-C3 Firmware & LittleFS
        run: |
          pio run -e esp32c3_supermini
          pio run -e esp32c3_supermini -t buildfs

      - name: Stage Web Flasher Artifacts & Generate Manifest
        run: |
          mkdir -p site/firmware
          cp web-flasher/index.html site/index.html

          BUILD_DIR=".pio/build/esp32c3_supermini"
          cp "$BUILD_DIR/bootloader.bin" site/firmware/
          cp "$BUILD_DIR/partitions.bin" site/firmware/
          cp "$BUILD_DIR/firmware.bin"   site/firmware/
          cp "$BUILD_DIR/littlefs.bin"   site/firmware/

          # Locate boot_app0.bin from PlatformIO Arduino-ESP32 package
          BOOT_APP0=$(find "$HOME/.platformio/packages/framework-arduinoespressif32" -name "boot_app0.bin" | head -n 1)
          cp "$BOOT_APP0" site/firmware/boot_app0.bin

          # Dynamically parse verified offsets from partitions_4mb.csv (otadata=57344, app0=65536, littlefs=3604480)
          read -r OTA_OFFSET APP0_OFFSET FS_OFFSET < <(python3 -c '
          import csv
          offsets = {}
          with open("partitions_4mb.csv") as f:
            for row in csv.reader(f):
              if not row or row[0].strip().startswith("#"): continue
              name, ptype, subtype, off = row[0].strip(), row[1].strip(), row[2].strip(), int(row[3].strip(), 0)
              if ptype == "data" and subtype == "ota": offsets["ota"] = off
              elif ptype == "app" and subtype == "ota_0": offsets["app0"] = off
              elif ptype == "data" and subtype in ("spiffs", "littlefs"): offsets["fs"] = off
          print(offsets["ota"], offsets["app0"], offsets["fs"])
          ')
          echo "Verified offsets -> otadata=$OTA_OFFSET app0=$APP0_OFFSET littlefs=$FS_OFFSET"

          VERSION="${GITHUB_REF_NAME:-dev}"
          cat > site/manifest.json <<EOF
          {
            "name": "ESP32-C3 Pocket Pet Keychain",
            "version": "${VERSION}",
            "new_install_prompt_erase": true,
            "new_install_improv_wait_time": 0,
            "builds": [
              {
                "chipFamily": "ESP32-C3",
                "parts": [
                  { "path": "firmware/bootloader.bin", "offset": 0 },
                  { "path": "firmware/partitions.bin", "offset": 32768 },
                  { "path": "firmware/boot_app0.bin",  "offset": ${OTA_OFFSET} },
                  { "path": "firmware/firmware.bin",   "offset": ${APP0_OFFSET} },
                  { "path": "firmware/littlefs.bin",   "offset": ${FS_OFFSET} }
                ]
              }
            ]
          }
          EOF

      - name: Upload GitHub Pages artifact
        uses: actions/upload-pages-artifact@v3
        with:
          path: site

  deploy:
    needs: build
    runs-on: ubuntu-latest
    environment:
      name: github-pages
      url: ${{ steps.deployment.outputs.page_url }}
    steps:
      - name: Deploy to GitHub Pages
        id: deployment
        uses: actions/deploy-pages@v4
```

---

## 6. ESP32-C3 Super Mini USB-C Flashing Notes & Troubleshooting

1. **Native USB Serial/JTAG (`ARDUINO_USB_CDC_ON_BOOT=1`)**:
   - ESP32-C3 Super Mini uses built-in USB-Serial/JTAG on GPIO18/GPIO19 (no external CP2102/CH340 chip needed on Windows 10/11, macOS, or Linux!).
   - On Linux, users must belong to the `dialout` (Ubuntu/Debian) or `uucp` (Arch) group so Chrome can open `/dev/ttyACM0`.
2. **Download Mode Recovery (if deep sleep prevents USB enumeration)**:
   - Because the keychain uses deep sleep (`IPowerService::enterDeepSleep`), USB CDC disconnects while asleep.
   - Hold **`BOOT`** → tap **`RST`** → release **`BOOT`** to keep the chip awake in ROM Download Mode for flashing.
3. **Browser Compatibility**:
   - Supported: Desktop Chrome 89+, Edge 89+, Opera 76+ over **HTTPS** (or `http://localhost`).
   - Not supported: Safari, Firefox, iOS browsers (Apple/Mozilla do not ship Web Serial API). For mobile updates after initial flash, users should use the built-in **Web Dashboard OTA (`POST /api/ota`)** over the keychain's Wi-Fi AP!
4. **Data Preservation vs. Fresh Install**:
   - Keep `"new_install_prompt_erase": true` for clean first-time flashes.
   - For minor firmware-only updates where users want to preserve NVS (pet stats, VIP contacts, Wi-Fi) and LittleFS `/custom/` images, publish a secondary `manifest-upgrade.json` containing **only** `firmware.bin` at `offset: 65536` (`0x010000`, `app0`) (or instruct users to use in-keychain **Wi-Fi OTA** which never touches NVS or LittleFS!).

---

## 7. Pre-Release Verification Checklist

- [x] **Verified `partitions_4mb.csv` offsets**: `nvs: 0x009000` (`36864`), `otadata: 0x00E000` (`57344`), `app0: 0x010000` (`65536`), `app1: 0x1C0000` (`1835008`), `littlefs: 0x370000` (`3604480`, size `0x090000` = 576 KB). `firmware.bin` (`1,539,804 B` / `87.0%`) and `littlefs.bin` (`589,824 B` partition, `data/www/index.html` `70,156 B`) fit cleanly.
- [x] **Verified PlatformIO env name**: `[env:esp32c3_supermini]` (`board = esp32-c3-devkitm-1`, `board_build.partitions = partitions_4mb.csv`).
- [ ] **Test clean flash on physical ESP32-C3 Super Mini `[UNVERIFIED — verify on hardware]`**: Verify boot, OLED init, SoftAP start, and `/www/index.html` serving immediately after Web Flasher completes.
- [ ] **Verify OTA round-trip `[UNVERIFIED — verify on hardware]`**: Upload `firmware.bin` through the Web Dashboard OTA tab (`POST /api/ota`) and confirm NVS + LittleFS custom images survive reboot.
- [ ] **Enable GitHub Pages**: Repository Settings → Pages → Source: **GitHub Actions**.
