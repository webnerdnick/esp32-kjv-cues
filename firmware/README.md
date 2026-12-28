# KJV Cues firmware (ESP32-S3)

ESP-IDF firmware for two Waveshare boards, from one source tree:

| Board | Screen | Build directory | Update manifest |
|---|---|---|---|
| ESP32-S3-Touch-AMOLED-1.8 | 368×448 | `build/` | `manifest.json` |
| ESP32-S3-Touch-AMOLED-2.06 (watch) | 410×502 | `build_2_06/` | `manifest-2_06.json` |

Both are ESP32-S3R8 (8MB octal PSRAM) with a CO5300 AMOLED over QSPI and
capacitive touch over I2C. On the 1.8, Waveshare's BSP detects the board
revision at boot (original SH8601 + FT3168, or newer CO5300 + CST816). The
2.06 has 32MB of flash, of which the first 16MB are used, and its mic goes
through an ES7210.

The board is a Kconfig choice (`main/Kconfig.projbuild`) that picks the BSP
(`main/idf_component.yml`). Board-specific code is under
`#if CONFIG_KJV_BOARD_AMOLED_2_06`. Layouts are written in 1.8 pixels and
scaled by `ui::px()` / `ui::font()` (`main/ui_scale.h`): 9/8 on the 2.06.

The TypeScript project at the repo root stays the source of truth for verse
data and acts as the test oracle for the C++ port.

## Toolchain

ESP-IDF **v5.5.6**, installed at `~/esp/esp-idf`:

```sh
mkdir -p ~/esp && cd ~/esp
git clone -b v5.5.6 --recursive --shallow-submodules --depth 1 https://github.com/espressif/esp-idf.git
cd esp-idf && ./install.sh esp32s3
```

Each shell session:

```sh
. ~/esp/esp-idf/export.sh
```

## Settings

Wi-Fi (2.4 GHz only) and the Soniox API key are set from a phone and saved
on the device:

- **First boot** (nothing saved): the screen shows a QR code to join the
  device's own network, `KJV-Cues-XXXX`. The setup page opens on the phone
  (or go to `http://192.168.4.1`). Saving tests the Wi-Fi first, then
  restarts.
- **Later:** open Settings (below) and tap **Change from phone**. Scan the QR
  code from a phone on the same Wi-Fi and enter the PIN shown on the screen.
  If the saved Wi-Fi isn't reachable, the button reads **Set up from phone**
  and restarts into setup.
- **Reset Wi-Fi & key** (tap twice) erases both and restarts into setup.

For development, `main/secrets.h` (copy `main/secrets.h.example`; gitignored)
supplies defaults until something is saved on the device or it is reset.
After editing it, touch `main/settings.cpp` so the next build picks it up.

## Bible data

The verse text, search index and topics live in one file, `data/kjv.bin`,
generated from the TypeScript sources at the repo root so the device and the
G2 app search identically:

```sh
npm ci                  # repo root, first time
npm run kjv             # only if public/kjv.json is missing
npm run device-data     # -> firmware/data/kjv.bin (~5 MB)
npm run device-golden   # -> firmware/data/golden.tsv (test vectors)
npm run test:device     # C++ core vs. the TypeScript output, on the PC
```

Flash it separately (only needed when the data changes; ~25 s):

```sh
cd firmware
idf.py reconfigure                      # once, after kjv.bin first exists
idf.py -p /dev/ttyACM0 bible-flash
```

## Build

```sh
cd firmware
./board.sh 1.8 build                      # = idf.py build
./board.sh 2.06 build                     # = idf.py -B build_2_06 -D KJV_BOARD=2.06 build
./board.sh 2.06 -p /dev/ttyACM0 flash     # any idf.py arguments
./board.sh 2.06 -p /dev/ttyACM0 bible-flash
```

Each board has its own sdkconfig (`sdkconfig` / `sdkconfig.2_06`, from
`sdkconfig.defaults` plus `sdkconfig.defaults.2_06`) and dependency lock
(`dependencies.lock` / `dependencies.lock.2_06`). They share
`managed_components/`, so switching boards re-downloads the other BSP.

## Updates over Wi-Fi

Settings → Firmware → Check looks at the latest GitHub release of
`webnerdnick/esp32-kjv-cues` and offers to install it if it's newer. The
update goes into the OTA slot that isn't running; the new version has to
start up and join Wi-Fi before it's kept, otherwise the next reset goes back
to the previous one.

To release, tag a commit and push the tag:

```sh
git tag v0.2.0 && git push origin v0.2.0
```

`.github/workflows/release.yml` builds it (ESP-IDF v5.5.6, from
`sdkconfig.defaults`, without `secrets.h`), checks the built version matches
the tag, and attaches `kjv_cues.bin` and `manifest.json` to the release.
Updates replace the app only; the Bible data partition stays as flashed.

## Send to a 7" display

Settings → **Send to 7" display** makes this board the microphone for a
Waveshare ESP32-S3-Touch-LCD-7 running the KJV Cues 7" firmware. The
transcript goes to the 7" as you speak, and the 7"'s Listen button starts and
stops listening here. The boards find each other over ESP-NOW, and over UDP
on the local network when the access points put them on different Wi-Fi
channels (mesh networks). The switch's hint shows the linked display.

`main/link_proto.h` and `main/link_transport.h` are shared with the 7"
firmware and must stay identical in both.

## Controls

- **Listen / Stop** button on screen, or tap the side **BOOT** button. The
  device starts paused; stopping disconnects from Soniox so no time is used.
- **Settings:** swipe up from the bottom of the screen, or hold **BOOT** for
  3 seconds. Tap Back to close.
- **Suggestions:** swipe left for older verses, right for newer.
- Hold a finger on the screen while it boots to recalibrate touch.

## Flash from WSL

The board has no USB-UART bridge, so it shows up as the ESP32-S3's native
USB Serial/JTAG device. In an admin PowerShell on Windows:

```powershell
usbipd list                      # find the "USB JTAG/serial debug unit" BUSID
usbipd bind --busid <BUSID>      # once per device; add --force if USBPcap is installed
usbipd attach --wsl --busid <BUSID>
```

Then in WSL:

```sh
idf.py -p /dev/ttyACM0 flash monitor
```

If `/dev/ttyACM0` is permission-denied, add yourself to `dialout`
(`sudo usermod -aG dialout $USER`, then restart WSL). If the board won't
enumerate, hold BOOT while tapping RESET to force download mode.

## Partitions (16MB)

| Name     | Size   | Purpose                                   |
|----------|--------|-------------------------------------------|
| nvs      | 24KB   | Wi-Fi credentials, API keys, settings     |
| otadata  | 8KB    | OTA slot selection                        |
| phy_init | 4KB    | RF calibration                            |
| ota_0/1  | 4MB ×2 | App slots for over-the-air updates        |
| bible    | ~7.9MB | KJV text + prebuilt search index (mmap)   |
