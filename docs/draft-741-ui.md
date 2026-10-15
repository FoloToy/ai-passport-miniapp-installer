[简体中文](draft-741-ui.zh_CN.md) · English

# Draft 741: Mint installer UI

## Provenance and scope

- Private draft: 741. Parent project: 592. Website parent revision: 1235.
- Upstream: https://github.com/SHLcy/ai-passport-miniapp-installer
- Actual baseline commit: `127c56bc97b7ea85bf4bfd2b52ce4e2d80a30566`.
- No verified mapping exists between website revision 1235 and this commit.
- The requested change was to improve the visual appearance of the installer.
- Created a separate local directory; existing projects were not overwritten. No upload, website project creation or device flashing was performed.
- SHLcy and FoloToy attribution, the original MIT LICENSE and third-party licenses remain intact.
- The upstream link records provenance; it is not the public source for this derivative. Future submission should use authorization bound to existing draft 741. No publishing authorization was used here.

## Implemented

Cream background, dark green typography, mint cards, three phase indicators, state icons, a percentage and download bar, and warm red error feedback. Covers WAIT, WIFI, WIFI READY, DOWNLOAD, VERIFY, DONE and ERROR. Retains the English bitmap font. Progress comes from the existing installer, clamped at 100; connection and validation screens show no fabricated percentage.

BLE, downloads, flash writes, partition layout and boot entry are unchanged. Uses the existing 240 by 24 pixel buffer (11,520 bytes), without a full-frame buffer or a new graphics library. The portable renderer produces the same pixels for host previews and firmware.

## Build and validation

Activate ESP-IDF 5.5.3, then run from the repository root:

```sh
idf.py -C recovery build
idf.py build
idf.py merge-bin -o FoloToy-AI-Passport-full.bin
python3 tools/verify_firmware.py build
python3 tools/build_recovery_bundle.py --application build/FoloToy-AI-Passport-full.bin --output build/AI-Passport-741-Mint-Installer-full.bin
```

Host renderer checks and seven-state PPM previews:

```sh
mkdir -p build/ui-preview
cc -std=c11 -Wall -Wextra -Werror -Irecovery/main tests/test_ui_render.c recovery/main/ui_render.c -o build/ui-preview/test_ui_render
build/ui-preview/test_ui_render build/ui-preview
```

Tests exercise 63 state/progress combinations, strip/full-frame equivalence, bottom-strip bounds and progress clamping. Final validation records and checksums are saved in `build/draft-741-report.json` and `build/validation/`.

The deliverable is `build/AI-Passport-741-Mint-Installer-full.bin`, a complete image for address 0x0, not the template demonstration image. It retains the upstream first-install behavior with blank application and Wi-Fi regions. Flashing replaces existing contents. No flashing was performed here.

## Limitations

Previews come from actual C raster code, not device screenshots. Physical display colors, BLE, provisioning, downloads, reboot and recovery buttons have not been hardware-tested. AddressSanitizer stalled during runtime initialization before main on this macOS host and was terminated. UndefinedBehaviorSanitizer passed; no ASan pass is claimed.
