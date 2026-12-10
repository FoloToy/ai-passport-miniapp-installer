<p align="right"><strong>简体中文</strong> · <a href="README.md">English</a></p>

# AI Passport 无线安装器

用手机为 AI Passport 安装社区玩法。本仓库是社区玩法 **592** 的源码，由 [SHLcy](https://github.com/SHLcy) 维护，基于 [FoloToy AI Passport](https://github.com/folotoy/ai-passport) 开发，保留原项目署名及许可。

## 使用方法

1. 首次通过 USB 刷入安装器完整固件，会清除原玩法和已保存的 Wi-Fi。
2. 打开 AI Passport 微信小程序，从「设备」首页连接设备，配置 2.4 GHz Wi-Fi。
3. 前往玩法社区，选择支持的玩法，点击「安装到设备」。保持设备开机联网，等待下载、安装并自动重启。
4. 后续换玩法时，关机后同时按住开机键和上键，进入安装模式后松开，再从小程序首页连接。Wi-Fi 会自动记住。

目前处于测试阶段。文件大小合适不代表一定兼容，详见[兼容规范](docs/development/engineering/ble-recovery-compatibility.zh_CN.md)。配套小程序是独立项目，不包含在此仓库中。

## 构建

激活 ESP-IDF 5.5.3 环境，在仓库根目录运行：

```bash
./tools/validate.sh
idf.py -C recovery build
python3 tools/build_recovery_bundle.py --application build/FoloToy-AI-Passport-full.bin
```

将 `build/FoloToy-AI-Passport-Recovery-FirstBoot-full.bin` 刷入地址 `0x0`。此完整包包含引导程序及永久安装器，应用和 Wi-Fi 配置留空。不要误刷模板演示固件。

## 源码位置

- `recovery/`：蓝牙连接、Wi-Fi 配网、HTTPS 下载、校验及安装界面。
- `bootloader_components/recovery_boot_hook/`：开机加上键入口及安装中断恢复。
- `tools/build_recovery_bundle.py`：生成首次安装完整固件。
- `tests/`：分区布局、按键时序及固件包校验测试。
- [开发及硬件文档](docs/README.zh_CN.md)。
