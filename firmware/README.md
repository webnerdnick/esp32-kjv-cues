# KJV Cues firmware (ESP32-S3)

ESP-IDF firmware for the Waveshare ESP32-S3-Touch-AMOLED-1.8. Waveshare's BSP detects
the board revision at boot (original SH8601 + FT3168, or newer CO5300 + CST816),
so one build runs on either.

Board: ESP32-S3R8, 8MB octal PSRAM, 16MB flash, 1.8" 368×448 AMOLED over QSPI,
capacitive touch over I2C.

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

## Build

```sh
cd firmware
idf.py set-target esp32s3   # first time only
idf.py build
```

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
