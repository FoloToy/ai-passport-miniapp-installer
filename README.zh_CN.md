<p align="right"><strong>简体中文</strong> · <a href="README.md">English</a></p>

# AI Passport 无线安装器

通过手机蓝牙配网与 Wi-Fi 下载，为 AI Passport 无线安装和切换社区玩法，首次刷入后无需再连电脑。本仓库基于 [FoloToy AI Passport](https://github.com/FoloToy/ai-passport) 开发，保留原项目署名及许可。

## 界面预览

| 扫码连接（中文） | 扫码连接（English） | 已联网待安装 | 正在安装 |
| :---: | :---: | :---: | :---: |
| ![通用直连二维码界面（中文）](docs/assets/installer-screen-qr.png) | ![通用直连二维码界面（英文）](docs/assets/installer-screen-qr-en.png) | ![设备已联网界面](docs/assets/installer-screen-online.png) | ![正在安装进度界面](docs/assets/installer-screen-installing.png) |

## 核心特性

- **中英文双语与双区构建（`cn` / `intl`）**：在扫码连接页按任意键即可在**中文 / English** 间一键切换（偏好持久化到 `netcfg@0x6BC000`）；编译期通过 `PASSPORT_REGION=cn|intl` 决定出厂默认语言与二维码域名（国内版默认中文 + `ai-passport.folotoy.cn`，海外版默认英文 + `ai-passport.folotoy.com`）。
- **通用扫码直连二维码**：首屏展示单个通用直连二维码（`ECC_QUARTILE` 纠错、圆角定位点与居中 Passport 徽标），微信扫一扫或 AI Passport App 均可直接扫码连接该设备。
- **v4.2 单遍高速无线安装**：支持最大 **6.64 MiB** 玩法，通过 TCP SACK/OOSEQ 与 BLE 共存调优显著提升下载速度，并内置 `cardid` 身份安全保管区（`0x356000` ↔ `0x6B4000`）与断电保护机制。
- **多 Wi-Fi 记忆与自动回连**：`netcfg@0x6BC000` 支持保存最近 **5 个 Wi-Fi**，开机自动扫描并优先连接信号最强的已保存网络。
- **可靠的开机进安装器检测**：Bootloader 钩子支持 ESP32-C3 SAR ADC1 零点自校准，精准区分上键与中/下键，兼容冷启动与 USB 复位进入，并带松手回弹防误触保护。

## 使用方法

1. 首次通过 USB 将完整安装器固件（`FoloToy-AI-Passport-Recovery-FirstBoot-full.bin`）刷入地址 `0x0`；若设备已烧录身份信息，也可仅将 `AI-Passport-Recovery.bin` 刷入 `0x6C0000`，以保留 `cardid` 与已保存 Wi-Fi。
2. 用微信或 AI Passport App 扫描屏幕二维码，或在小程序 / App 的「**通行证**」页选择屏幕上显示的 4 位设备尾号，配置 2.4 GHz Wi-Fi 网络。
3. 前往玩法社区，选择支持的玩法，点击「**安装到设备**」。保持设备开机联网，等待下载、校验、安装并自动重启。
4. 后续切换玩法时，关机后同时按住**开机键 + 上键**进入无线安装器后松开，设备会自动回连已保存的 Wi-Fi。

固件兼容要求详见[兼容规范](docs/development/engineering/ble-recovery-compatibility.zh_CN.md)。配套手机 App 与微信小程序位于独立仓库，不包含在本仓库中。

## 构建与刷入

激活 ESP-IDF 5.5.3 环境，在仓库根目录运行：

```bash
./tools/validate.sh
# 国内版（默认中文界面 + ai-passport.folotoy.cn）
idf.py -C recovery -B build-cn -DPASSPORT_REGION=cn build
python3 tools/build_recovery_bundle.py --recovery-build build-cn --application build/FoloToy-AI-Passport-full.bin

# 海外版（默认英文界面 + ai-passport.folotoy.com）
idf.py -C recovery -B build-intl -DPASSPORT_REGION=intl build
python3 tools/build_recovery_bundle.py --recovery-build build-intl --application build/FoloToy-AI-Passport-full.bin --output build/FoloToy-AI-Passport-Recovery-FirstBoot-intl-full.bin
```

- **首次完整刷入（`0x0`）**：刷入 `build/FoloToy-AI-Passport-Recovery-FirstBoot-full.bin` 到 `0x0`。该完整包包含引导程序、分区表与永久无线安装器，应用与 Wi-Fi 配置留空。
- **仅更新安装器分区（`0x6C0000`）**：将 `recovery/build/AI-Passport-Recovery.bin` 刷入 `0x6C0000`（如更新了 Bootloader 钩子，同步刷入 `0x0`），不会擦除 `cardid@0x356000` 与 `netcfg@0x6BC000`。

## 源码位置

- `recovery/`：BLE 蓝牙服务、5 网络 Wi-Fi 配网、v4.2 单遍 HTTPS 安装引擎与 12 行分带渲染界面。
- `bootloader_components/recovery_boot_hook/`：带 SAR ADC1 自校准的开机加上键入口及安装中断恢复。
- `tools/build_installer_art.py`：从思源黑体 Medium 打包 `recovery/main/installer_screen.c` 所需字形。
- `tools/build_recovery_bundle.py`：生成首次安装完整固件包。
- `tests/`：分区布局、流式校验、234 次断电恢复演练、按键时序及固件包验证的 host tests。
- [开发及硬件文档](docs/README.zh_CN.md)。
