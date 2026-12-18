<p align="right">
  <a href="AGENTS.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# Repository Guidelines for AI Agents

This file is the only mandatory entry point for AI-assisted work in this repository. Read task-specific documents from the routing table below; do not load every README by default.

## Project and safety baseline

- Target: ESP32-C3, 8 MB Flash, no PSRAM, ESP-IDF 5.5.3.
- Preserve mini-program and App Wi-Fi install compatibility: the 6 MiB public application limit, `netcfg` at `0x6BC000`, permanent `recovery` at `0x6C0000` (`0x140000` max), `cardid` vaulting (`0x356000` <-> `0x6B4000`), and the power-on-with-UP bootloader hook are mandatory contracts.
- Preserve existing user changes. Start with `git status --short --branch`; never overwrite or clean unrelated files.
- Hardware facts follow this priority: product specifications and measured results -> `components/bsp/include/bsp_pins.h` -> BSP headers and implementation -> hardware guide -> README/demo code. If a task requires a hardware detail not defined by these sources, ask the user instead of guessing.
- Reusable board logic belongs in `components/bsp`; pages, state machines, animations, and application tasks belong in `main`; permanent Wireless Installer code belongs in `recovery/`.
- LVGL is not thread-safe. Code outside the LVGL task must hold `bsp_lvgl_lock()` while accessing LVGL objects.
- Button callbacks must stay non-blocking. Audio, storage, networking, and other slow operations belong in worker tasks.
- A demo must stop every task, timer, callback, and event handler that can access its UI before deleting the screen.
- Keep testable state machines, protocols, timing, and layout calculations independent from ESP-IDF/LVGL and cover them with host tests.
- Never commit credentials, device QR secrets, private keys, personal data, or unsanitized logs. Do not include individual maintainer names in project documentation.
- Every maintained Markdown document uses English at its default `.md` path and Simplified Chinese in a paired `.zh_CN.md` file. Keep both versions aligned and retain reciprocal language links.

## Wireless Installer (`recovery/`) & Bootloader Invariants

- **Standalone Recovery build**: `recovery/` is an independent ESP-IDF project (`idf.py -C recovery build`) targeting the `0x140000` slot at `0x6C0000`. Keep `CONFIG_SPI_FLASH_DANGEROUS_WRITE_ALLOWED=y` in `recovery/sdkconfig.defaults` so `0x8000` partition-table relocation succeeds; remove stale `recovery/sdkconfig` whenever `recovery/sdkconfig.defaults` changes.
- **Band-rendered 240x320 display (`recovery/main/ui_min.c`)**: `320` is not divisible by `12`. Always clamp the final band height (`int rows = y + 12 > 320 ? 320 - y : 12;`), mark `drawn = version` when `y + rows == 320`, enable backlight only after the first full frame is flushed, and keep the button arming guard (`bsp_button_read_mv() >= 1900` before handling clicks) so releasing `UP` after entering Recovery never triggers a false key event.
- **Glyph packing (`recovery/main/installer_glyphs.h`)**: Every time UI text in `recovery/main/installer_screen.c` changes, regenerate `recovery/main/installer_glyphs.h` using `tools/build_installer_art.py --font <SourceHanSansSC-Medium.otf>`. Missing code points are silently skipped on screen.
- **Universal QR, dual-region builds & runtime language (`recovery/main/installer_codes.c`, `recovery/main/installer_screen.c`, `recovery/main/ui_min.c`)**: Build `recovery/` with `-DPASSPORT_REGION=cn` (default: Chinese UI + `https://ai-passport.folotoy.cn/install/<SN>`) or `-DPASSPORT_REGION=intl` (`PASSPORT_INTL=1`: English default UI + `https://ai-passport.folotoy.com/install/<SN>`). Never leak `.com` URLs into CN binaries or `.cn` URLs into INTL binaries. Pressing any key on the idle QR screen toggles Chinese/English at runtime and persists the choice to `netcfg@0x6BC000` (`ui/lang`). Keep the app-tab hint aligned with the mobile app's **Passport** tab naming.
- **Multi-Wi-Fi `netcfg` (`recovery/main/wifi_install.c`)**: Stores up to 5 networks in NVS blob `list` while keeping legacy `ssid`/`password` keys synced to the most recent network for backward compatibility, and auto-reconnects to the strongest in-range saved AP without blocking incoming BLE commands.
- **Bootloader ADC1 self-calibration (`bootloader_components/recovery_boot_hook/recovery_boot_hook.c`)**: Calibrate ESP32-C3 SAR ADC1 zero offset before sampling `GPIO0` (`ADC1_CH0`) so `UP` (`raw < 180`) is reliably distinguished from `DOWN`/`OK` across power-on, brownout, and USB resets.
- **Safe USB flashing during development**: Flashing `build/FoloToy-AI-Passport-Recovery-FirstBoot-full.bin` at `0x0` erases `0x356000` (`cardid`) and `0x6BC000` (`netcfg`). When testing on a provisioned device, flash only `0x6C0000` (`recovery/build/AI-Passport-Recovery.bin`) — plus `0x0` bootloader and `0x8000` partition table if changed — instead of wiping the full 8 MB image.

## Task-specific context routing

| Task | Read before editing |
| --- | --- |
| Any code change | `docs/development/ai-guide.md`, relevant headers and neighboring implementation |
| Wireless Installer UI, QR, Wi-Fi, or install engine | `recovery/main/recovery_main.c`, `recovery/main/installer_screen.c`, `recovery/main/ui_min.c`, `recovery/main/wifi_install.c`, `recovery/main/install_engine.c` |
| Bootloader Recovery entry hook | `bootloader_components/recovery_boot_hook/recovery_boot_hook.c`, `bootloader_components/recovery_boot_hook/recovery_hold.h` |
| Environment bootstrap or missing toolchain | `docs/development/engineering/environment-setup.md` |
| BSP, pins, buses, display, audio, battery | `docs/hardware-design/AI_HARDWARE_DEVELOPMENT_GUIDE.md`, `components/bsp/include/bsp_pins.h` |
| Demo or menu | `main/demo.h`, `main/main.c`, the nearest `main/demo_*.c` implementation |
| Build, test, dependencies, partitions | `docs/development/engineering/build-and-test.md`, `docs/development/engineering/ble-recovery-compatibility.md`, `sdkconfig.defaults`, `recovery/sdkconfig.defaults`, `partitions.csv` |
| CI or release | the matching file in `docs/development/ci/CI-*.md` and `.github/workflows/` |
| Project completion | `docs/development/release/project-completion.md` (then the `issue-suggestions` or `experience-pr` skill) |
| Documentation | `docs/contribution/doc-conventions.md`, `docs/README.md` |
| Commit or PR | `docs/contribution/commit-and-pr.md` |

Use `docs/README.md` for the product overview and the documentation index. For the detailed AI development workflow — context setup, source-of-truth priority, application/BSP boundary, runtime invariants, material placement, and delivery format — read `docs/development/ai-guide.md`. Fork-specific workflow is in `docs/fork-guide.md` and is not required for ordinary upstream development.

## Required validation and delivery

Run the smallest relevant check while iterating, then run the complete gate before delivery:

```bash
./tools/validate.sh --static    # repository checks + host tests
./tools/validate.sh --firmware  # ESP-IDF build + merged-image verification
./tools/validate.sh             # complete gate
idf.py -C recovery build        # standalone Wireless Installer build
python3 tools/build_recovery_bundle.py --application build/FoloToy-AI-Passport-full.bin
```

The complete gate requires an activated ESP-IDF 5.5.3 environment. Do not describe a successful build as hardware validation. Final delivery must report these fields separately:

```text
Build: PASS / FAIL / NOT RUN
Host tests: PASS / FAIL / NOT RUN
Device tests: PASS / FAIL / NOT RUN
Unverified: remaining board, instrument, or user checks
```

Create commits and push only when the user requests them or the active workflow explicitly requires them. Record user-visible changes in `docs/CHANGELOG.md` and `docs/CHANGELOG.zh_CN.md`; internal refactors, CI maintenance, typo fixes, and generated-file refreshes do not require a changelog entry.

Community guidance is in `.github/CONTRIBUTING.md`, `.github/CODE_OF_CONDUCT.md`, `.github/SECURITY.md`, and `.github/SUPPORT.md`.
