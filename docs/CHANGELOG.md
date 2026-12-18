<p align="right">
  <a href="CHANGELOG.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# Changelog

## Unreleased

- Added Scheme A bilingual support to the Wireless Installer: compile-time `PASSPORT_REGION=cn|intl` selects the default language and domain (`ai-passport.folotoy.cn` vs `ai-passport.folotoy.com`), while pressing any button on the idle QR screen toggles between Chinese and English at runtime and persists the preference in `netcfg`.

- Simplified the Wireless Installer idle screen to show only the single universal `/install/<SN>` QR code and removed the second App-download QR page and Up/Down page-switching hint.

- Synced recent Recovery improvements from `FoloToy/ai-passport-default-firmware`: switched the first screen's QR code to the universal `https://ai-passport.folotoy.cn/install/<SN>` link (`ECC_QUARTILE` with rounded finder patterns and centered Passport emblem) and updated the tab prompt to reference "Passport", added 5-network Wi-Fi credential memory with strongest-RSSI auto-reconnect, added ESP32-C3 SAR ADC1 zero-offset self-calibration and USB-reset entry to the bootloader hook, added button release-bounce arming, and fixed the 320 px last-band clipping bug in `ui_min.c` that caused bottom-line truncation and continuous redraw flicker.

- Synced the root BSP CW2017 battery driver (`components/bsp/src/bsp_battery.c`) and hardware docs from upstream `FoloToy/ai-passport`: replaced the legacy 520 mAh profile with the official Wanli New Energy 500 mAh `profile2 / XIL40X / 2026-10-20` 80-byte profile (`assets/battery/wanli-500mah-profile2-xil40x-20261020.txt`), including cold-start implausible-reading filtering and soft-degrade recovery.

- Switched the installer screen glyphs from LXGW WenKai Medium to Source Han Sans SC Medium (`SourceHanSansSC-Medium.otf`, OFL 1.1, `recovery/main/SourceHanSansSC-v2.005-OFL.txt`), matching the FORCE'26 firmware font and aligning baseline/widths for zero clipping across all CJK and ASCII UI labels.

- The installer's first screen now has two codes instead of three: the WeChat mini program code, and one App download code for both Android and iPhone that opens `https://ai-passport.folotoy.cn/get-app/`. Store links (the APK version, TestFlight or the App Store) now change on the website without updating the installer.

- The installer now accepts plays up to 6.64 MiB (phones previously limited it to 3.27 MiB). It moves the device identity from `0x356000` to a verified vault at `0x6B4000` before installing a large play and puts it back for a small one; a power loss at any point keeps one good copy. It also accepts apps that start outside `0x10000` and shrinks empty resource partitions to fit. Reports Recovery 4.1 and capability flags `0x10`/`0x20`. Downloads favour Wi-Fi with a larger TCP window. Ported from the default firmware's Recovery; the image is 890,016 bytes.

- The installer's first screen now has three codes switched with the up and down keys (shown as 1/3, 2/3, 3/3): the WeChat mini program code, an Android APK download code, and an iPhone TestFlight code. The Android and iOS codes are generated at runtime from their links, and the mini program code is stored at 1 bit per pixel, so the installer shrinks to 885,456 bytes (about 15 KB smaller). The title now reads "Wireless Installer" in Chinese. Glyphs and the code image come from the new `tools/build_installer_art.py`.

- The installer screen now guides the user, ported from the default firmware's Recovery. Before a phone connects it shows the AI Passport mini program code, "scan with WeChat, or open the App" and the device's four-character suffix to pick. After connecting it shows the next step for each stage (choose 2.4 GHz Wi-Fi, pick a play in the community, verifying/installing progress, Wi-Fi, error and incompatible-play hints), and the buttons can open a per-device App install QR code. Screen text is Simplified Chinese. Adds about 53 KB (Recovery is 900,336 bytes, 31% of its slot free). Third-party: Project Nayuki QR Code generator v1.8.0 (MIT, `recovery/components/installer_qr/LICENSE`) and glyphs from LXGW WenKai (OFL 1.1, `recovery/main/LXGW-WenKai-OFL.txt`).

- Installation now verifies before it erases: Recovery downloads the package once to check its SHA-256, partition table and application image, and only then erases and writes on a second download, so a bad or tampered file no longer wipes the installed play. It erases only the application's real size, reads back the journal and table backup, reports Wi-Fi loss to the phone, and refuses a reboot command during an installation. Progress now covers verification (0-39 %) and writing (40-99 %). Ported from the default firmware's Recovery; adds about 1.2 KB.

- The installer screen now reads "AI PASSPORT / WIRELESS / INSTALLER". The installer firmware is about 24% smaller (1,110,624 → 845,408 bytes) after removing TLS server, Wi-Fi SoftAP/enterprise, IPv6, BLE pairing and legacy cipher code it never used; the BLE protocol, Wi-Fi setup and HTTPS install are unchanged.

- Renamed the project from Mini Program Play Installer to AI Passport Wireless Installer.

- Removed Recovery device-code and Bluetooth PIN prompts. The mini-program now connects directly before Wi-Fi setup and installation.

- Added the supplied 80-byte CW2017 profile for the specified 520 mAh cell, including content/update-flag checks, verified writes, the required restart sequence, and bounded SOC-readiness polling.

- Reorganized the documentation by function area with a dual entry point: the root `AGENTS.md` is now a thin router (hard constraints + task routing only) and the detailed AI workflow lives in `docs/development/ai-guide.md`; `agent-guide.md` was folded in. `docs/development/` gained a second level (`engineering/`, `ci/`, `release/`), and the `plays/` application archive and `experiences/` moved into a `docs/reference/` area with a dedicated README. Removed `docs/software-design/` (empty scaffold); folded the three `assets/{fonts,images,music}/README` leaves into the `assets/` README; flattened the six `project-completion` sub-documents into a single file; and unified each directory to a single README, eliminating every `INDEX` file and a duplicated experience index. All cross-references and bibliographic links were updated; no content was dropped.

- Made mini-program BLE install compatibility a template-level invariant: fixed
  protected `cardid`/Recovery partitions, retained the five-second UP-key
  Recovery boot hook, and added CI validation for merged-image structure,
  partition MD5/ranges, the 3 MB app limit, and protected payload exclusion.
- Documented a release-title convention for multi-app releases: name tags as `v<version>-<app-name>` (e.g. `v0.1.0-voice-keychain`) so the release title carries the version and the app, and confirm the title after the release is published so a release list is scannable by app.
- Added a post-release follow-up workflow: an `issue-suggestions` skill for filing user feedback as issues against the upstream project, an `experience-pr` skill for submitting reusable development experience as a documentation PR, a `docs/experiences/` directory for per-entry experience files, and supporting `project-completion`, `file-issues`, and experience-index documents.
- Simplified the tracked repository root: moved GitHub-recognized community documents into `.github/`, moved the changelog into `docs/`, updated every reference, and added a root-document allowlist to repository checks.
- Repository-wide language policy: every maintained Markdown default `.md` file is English, Simplified Chinese uses a paired `.zh_CN.md`, and both provide language switches. Static checks reject missing peers, missing switches, and Chinese prose in English defaults.
- Phase one of the AI development workflow: streamlined task-based context routing, unified local/CI validation, added PR checks and a template, and committed the dependency lock for reproducible builds.
- PR review fixes: pinned GitHub Actions to full commit SHAs, split build/release jobs by least privilege, disabled persisted sync checkout credentials, added Feature Request and Usage Question forms, clarified private security-report fallback, and corrected stale README, CI-trigger, and branch descriptions.
- Changed commit titles, PR titles, and PR bodies from Chinese-default to English; updated the Chinese punctuation rule so it no longer applies to PR descriptions.
- Reworked `build-firmware.yml` to pass `SDKCONFIG_DEFAULTS=sdkconfig.defaults`, enable `partitions.csv`, preserve the 8 MB image header, merge a flashable `FoloToy-AI-Passport-full.bin`, publish only that artifact, and use Actions cache v5.
- Integrated upstream PR #6 to resolve PR #4 conflicts: Wi-Fi, Bluetooth LE, radio lifecycle, and low-power demos; a 3 MB factory partition; build/menu/configuration updates; hardware-guide coverage; and bilingual capability tables.
- Defined English imperative Conventional Commit formatting for both commits and PR titles.
- Removed stale sync-workflow template comments and generalized an irrelevant Redis TTL rule to cache components.
- Added Chinese punctuation, credential safety, and recoverable file-deletion conventions.
- Expanded source-comment requirements for functions, state, ownership, concurrency, timing, registers, and magic values.
- Removed AI execution instructions from product READMEs so they remain human-facing product and repository overviews.
- Added `docs/development/agent-guide.md` as the focused AI workflow guide.
- Updated `AGENTS.md`, `docs/INDEX.md`, and the development index for the agent guide.
- Documented why the root README path is reserved for fork owners and how GitHub README precedence supports it.
- Created `main-update` from the upstream-aligned baseline and combined the repository-structure, firmware-CI, and upstream-sync work.
- Corrected the merged documentation index, workflow path, project tree, and CI references.
- Moved CI documentation from software design to `docs/development/`.
- Moved fork-only documentation assets from `assets/docs/` to `docs/assets/`.
- Moved the upstream English/Chinese project READMEs under `docs/` and renamed the documentation catalog to `docs/INDEX.md`.
- Initialized `AGENTS.md`, `CLAUDE.md`, and `CHANGELOG.md`.
- Standardized the initial project README language filenames.
- Added the `docs/`, `assets/`, and `skills/` directory structure.
- Moved the upstream hardware guide into `docs/hardware-design/`.
- Standardized subdirectory README capitalization and introduced fork conventions.
- Allowed fork-owned root README and supplemental documentation content on fork `main`.
- Added and documented the fork-only supplemental-document directory.
- Moved the build CI document to its dedicated CI branch before consolidation.
- Documented clean-`main` reasons, the direct-development exception, and Actions enablement for forks.
- Split the original agent rules into contribution, development, and fork documents with a compact root index.
- Updated software-design and project README references for the new documentation structure.
- Added the documentation catalog and task-triggered routing based on the earlier repository model.
- Added bilingual contribution, code-of-conduct, security, and support documents tailored to this ESP-IDF and fork workflow.

## Recovery compatibility repair

- Protocol 4 installs source data and OTA partitions alongside the application.
- Interrupted installation enters permanent Recovery using a journal and table backup.
- Saved Wi-Fi remains separate; Wi-Fi progress notifications are limited to percentage changes.

- Recovery entry now allows a 1.2-second startup window, tolerates brief button bounce, while retaining the five-second hold.

- Enter Recovery by powering on with UP held; replace the five-second hold with a 200 ms debounce.
