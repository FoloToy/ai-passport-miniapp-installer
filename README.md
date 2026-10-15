<p align="right"><a href="README.zh_CN.md">简体中文</a> · <strong>English</strong></p>

# Mini Program Play Installer

Install community plays on AI Passport from your phone. This is the source for community project **592**, maintained by [SHLcy](https://github.com/SHLcy). It is based on [FoloToy AI Passport](https://github.com/folotoy/ai-passport); original attribution and licensing are retained.

## Local derivative: Mint installer UI

This directory is the local creative version for private draft **741**, based on SHLcy's project 592. It changes the device installer UI. Original author attribution and the FoloToy MIT license are retained.

Adds light cards, state icons, three phase indicators and a download progress bar. See the [derivative record](docs/draft-741-ui.md) for provenance, build and validation details. This version has not been uploaded to the community website.

## Use

1. Install the complete installer image over USB once. This clears the previous play and saved Wi-Fi.
2. Open the AI Passport WeChat mini program, connect from the Device home page and configure a 2.4 GHz Wi-Fi network.
3. Open the play community, select a supported play and tap Install to Device. Keep the device powered on and online while it downloads, installs and restarts.
4. To change plays later, turn the device off, hold Power and Up together until installation mode appears, then reconnect from the mini program home page. Wi-Fi is remembered.

This project is in testing. File size alone does not guarantee compatibility; see the [compatibility contract](docs/development/engineering/ble-recovery-compatibility.md). The companion mini program is a separate project and is not included here.

## Build

Activate ESP-IDF 5.5.3, then run from the repository root:

```bash
./tools/validate.sh
idf.py -C recovery build
python3 tools/build_recovery_bundle.py --application build/FoloToy-AI-Passport-full.bin
```

Flash `build/FoloToy-AI-Passport-Recovery-FirstBoot-full.bin` at address `0x0`. The package contains the bootloader and permanent installer with an empty application and Wi-Fi configuration. Do not flash the template demo image instead.

## Source map

- `recovery/`: BLE connection, Wi-Fi provisioning, HTTPS download, validation and installation UI.
- `bootloader_components/recovery_boot_hook/`: Power + Up entry and interrupted-install recovery.
- `tools/build_recovery_bundle.py`: complete first-install package generator.
- `tests/`: host checks for layout, entry timing and package validation.
- [Development and hardware documentation](docs/README.md).
