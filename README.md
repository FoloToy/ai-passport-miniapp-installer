<p align="right"><a href="README.zh_CN.md">简体中文</a> · <strong>English</strong></p>

# AI Passport Wireless Installer

Install community plays on AI Passport over Wi-Fi from your phone — no USB cable needed after the initial setup. This repository is based on [FoloToy AI Passport](https://github.com/FoloToy/ai-passport); original attribution and licensing are retained.

## Screenshots

| Scan to Connect (CN) | Scan to Connect (EN) | Online & Ready | Installing |
| :---: | :---: | :---: | :---: |
| ![Universal install QR screen (Chinese)](docs/assets/installer-screen-qr.png) | ![Universal install QR screen (English)](docs/assets/installer-screen-qr-en.png) | ![Online ready screen](docs/assets/installer-screen-online.png) | ![Installing progress screen](docs/assets/installer-screen-installing.png) |

## Key Features

- **Bilingual UI & Dual-Region Builds (`cn` / `intl`)**: Press any key on the QR screen to toggle between **Chinese** and **English** at runtime (saved to `netcfg@0x6BC000`). Build-time `PASSPORT_REGION=cn|intl` sets the default language and QR domain (`https://ai-passport.folotoy.cn/install/<SN>` for CN, `https://ai-passport.folotoy.com/install/<SN>` for INTL).
- **Universal Scan-to-Connect QR**: Displays a single unified `ECC_QUARTILE` QR code with rounded finder patterns and centered Passport emblem so scanning with WeChat or the AI Passport App connects directly to the device.
- **Fast Single-Pass Wi-Fi Installation (v4.2)**: Streams plays up to **6.64 MiB** directly over HTTPS with TCP SACK/OOSEQ and BLE coexistence tuning, automatic `cardid` identity vaulting (`0x356000` ↔ `0x6B4000`), and power-loss-safe partition table updates.
- **Multi-Wi-Fi Memory**: Remembers up to **5 Wi-Fi networks** in `netcfg@0x6BC000` and automatically reconnects to the strongest in-range saved network.
- **Reliable Recovery Boot Hook**: ESP32-C3 SAR ADC1 zero-offset self-calibration cleanly distinguishes `UP` from `DOWN`/`OK` on the resistor ladder across power-on and USB resets, paired with release-bounce button arming.

## Use

1. Flash the complete first-boot installer image (`FoloToy-AI-Passport-Recovery-FirstBoot-full.bin`) at `0x0` over USB once, or update only the Recovery partition (`AI-Passport-Recovery.bin`) at `0x6C0000` to keep existing device identity (`cardid`) and saved Wi-Fi (`netcfg`).
2. Scan the QR code on screen with WeChat or the AI Passport App — or open the **Passport** tab in the mini program / App and select the 4-character device suffix shown on screen — then configure a 2.4 GHz Wi-Fi network.
3. Open the play community, choose a supported play, and tap **Install to Device**. Keep the device powered on while it downloads, verifies, installs, and restarts.
4. To switch plays later, power off the device, hold **Power + Up** until the Wireless Installer screen appears, and reconnect from your phone. Saved Wi-Fi networks reconnect automatically.

Compatibility rules are documented in the [compatibility contract](docs/development/engineering/ble-recovery-compatibility.md). Companion mobile apps and the WeChat mini program live in separate repositories.

## Build

Activate ESP-IDF 5.5.3, then run from the repository root:

```bash
./tools/validate.sh
# China edition (default: Chinese UI + ai-passport.folotoy.cn)
idf.py -C recovery -B build-cn -DPASSPORT_REGION=cn build
python3 tools/build_recovery_bundle.py --recovery-build build-cn --application build/FoloToy-AI-Passport-full.bin

# International edition (English default UI + ai-passport.folotoy.com)
idf.py -C recovery -B build-intl -DPASSPORT_REGION=intl build
python3 tools/build_recovery_bundle.py --recovery-build build-intl --application build/FoloToy-AI-Passport-full.bin --output build/FoloToy-AI-Passport-Recovery-FirstBoot-intl-full.bin
```

- **First-time full flash (`0x0`)**: Flash `build/FoloToy-AI-Passport-Recovery-FirstBoot-full.bin` at `0x0`. This image includes the bootloader, partition table, and permanent Wireless Installer with an empty application and blank Wi-Fi config.
- **Recovery-only update (`0x6C0000`)**: Flash `recovery/build/AI-Passport-Recovery.bin` at `0x6C0000` (and `bootloader.bin` at `0x0` if the bootloader hook changed) to preserve `cardid@0x356000` and `netcfg@0x6BC000`.

## Source Map

- `recovery/`: BLE GATT service, 5-network Wi-Fi provisioning, single-pass HTTPS installer engine, and 12-row band-rendered UI.
- `bootloader_components/recovery_boot_hook/`: SAR ADC1 self-calibrating Power + Up entry hook and interrupted-install recovery.
- `tools/build_installer_art.py`: Packs Source Han Sans SC Medium glyphs used by `recovery/main/installer_screen.c`.
- `tools/build_recovery_bundle.py`: Generates the complete first-boot installer package.
- `tests/`: Host tests covering partition layout, stream validation, 234 power-cut install recovery cases, entry timing, and bundle verification.
- [Development and hardware documentation](docs/README.md).
