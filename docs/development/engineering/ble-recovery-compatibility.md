<p align="right">
  <a href="ble-recovery-compatibility.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# Mini-Program Wi-Fi Recovery Contract

This repository builds community applications for ESP32-C3 AI Passport devices with 8 MiB flash. The first-boot factory bundle has an empty application partition, so it starts Recovery at `0x6C0000` immediately. After an application is installed, powering on while holding UP enters Recovery again (200 ms debounce; no five-second hold).

## Template flash layout and upload limit

| Partition | Offset | Size |
| --- | ---: | ---: |
| Application | `0x10000` | `0x650000` (6.31 MiB) |
| Shared app storage | `0x660000` | `0x4000` |
| Saved Wi-Fi configuration | `0x6BC000` | `0x4000` |
| Recovery | `0x6C0000` | `0x140000` (1.25 MiB) |

The public application image limit is **6 MiB (`0x600000`)**. Keep the remaining space in the application partition as margin. The template has no `cardid` partition; protocol 4 retains one when a legacy application declares it. The BLE name is derived from the Wi-Fi STA MAC address.

Upload the validated merged image `build/FoloToy-AI-Passport-full.bin`. It must contain the bootloader, a partition table with a valid MD5 marker, and the application image at `0x10000`. Its byte range must end before `netcfg`; neither saved credentials nor Recovery code may be included. Protocol 4 also installs resource partitions as described below.

The mini-program connects directly over BLE, scans nearby Wi-Fi networks, and sends credentials without a device code or Bluetooth PIN. Recovery saves the credentials in `netcfg`, keeps BLE active, accepts a direct HTTPS URL, file size and SHA-256, streams the image over Wi-Fi, verifies the complete download and application image, then reboots. The URL must return HTTP 200 with an exact Content-Length and a trusted TLS certificate; redirects and chunked responses are not supported. Nearby BLE clients can submit Wi-Fi credentials and installation commands while Recovery is running, so do not leave a device in Recovery around untrusted phones.

The application does not need to implement BLE or Wi-Fi. Recovery remains installed across normal community installs, but software running on the ESP32-C3 can technically write flash; the partition layout alone is not hardware write protection. Saved Wi-Fi credentials are readable by community applications.

## Build and install

```bash
./tools/validate.sh --firmware
idf.py -C recovery build
python3 tools/build_recovery_bundle.py --application build/FoloToy-AI-Passport-full.bin
```

The output `build/FoloToy-AI-Passport-Recovery-FirstBoot-full.bin` includes a bootloader and Recovery, with the application and Wi-Fi configuration left blank. Flash it at `0x0` to provision a device; its screen should show Recovery waiting for the mini-program. On a provisioned device, use the mini-program to install community firmware. A raw `0x0` write of the factory bundle would erase the installed application and saved Wi-Fi.

## Recovery protocol 4 installation

Protocol 4 reads the source partition table and installs the factory application,
NVS, OTA slots, and resource partitions together. It retains partition addresses
where they fit below `0x6B4000`; data partitions outside this range are relocated
by label. Applications using hard-coded flash addresses need separate review.
The installer accepts applications up to `0x6A4000` (6.64 MiB), starting at any
64 KiB slot of the source image; the limit for public uploads stays 6 MiB. A
merged download may be up to
8 MiB, but its application and resource allocations must fit the usable region.
OTA selection data is cleared so the installed factory application boots first.
Source bootloaders and source Recovery images are never installed.

The device identity (serial number and key) is at `0x356000`-`0x359FFF`.
Applications up to 3.27 MiB leave it there. For a larger one, Recovery first
copies it to the vault at `0x6B4000`-`0x6B7FFF`, verifies the copy, and records
that in the second word of the installation marker before erasing anything.
Installing a smaller application later puts it back. A large application cannot
read the identity at `0x356000`. Recovery reports version 4.1 and capability
flags `0x10` (vault) and `0x20` (relocation); clients limit applications to
3.27 MiB when the flags are missing.

Recovery downloads the file twice. The first pass writes nothing: it checks
the file SHA-256, the merged partition table, and the application's segment
headers, checksum and appended hash, and measures the real application size.
Only then does it set the marker, erase the application's real size (not the
whole partition) plus the other target partitions, and download again to
write. A bad link, truncated file or tampered package therefore leaves the
installed application untouched. Progress reports 0-39 % while verifying and
40-99 % while writing. A reboot command is refused while an installation is
running.

`0x6B8000` stores an installation-in-progress marker and `0x6B9000` stores a
backup partition table. The bootloader enters permanent Recovery whenever the
marker is present. Recovery restores the previous table after interrupted
installation; this permits retry, not rollback of the overwritten application.
The marker is cleared only after SHA-256, application verification, and table
write/readback succeed. `netcfg` and permanent Recovery are preserved.

Older Recovery versions require a USB update including the bootloader. File size
alone cannot establish runtime compatibility. The current Pocket Scroll image
exceeds the 6 MiB application limit and needs a smaller build.
