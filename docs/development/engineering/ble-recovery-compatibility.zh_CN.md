<p align="right">
  <strong>简体中文</strong> · <a href="ble-recovery-compatibility.md">English</a>
</p>

# 小程序 Wi-Fi Recovery 兼容规范

本仓库用于构建 ESP32-C3、8 MiB Flash 的 AI Passport 社区玩法。首刷整包的应用分区为空，开机会直接进入位于 `0x6C0000` 的 Recovery。安装玩法后，关机状态下同时按住开机键和上键即可进入 Recovery（200 毫秒消抖，无需等待五秒）。

## 模板分区和上传上限

| 分区 | 地址 | 大小 |
| --- | ---: | ---: |
| 应用 | `0x10000` | `0x650000`（约 6.31 MiB） |
| 玩法共享存储 | `0x660000` | `0x4000` |
| 已保存的 Wi-Fi 配置 | `0x6BC000` | `0x4000` |
| Recovery | `0x6C0000` | `0x140000`（1.25 MiB） |

公开上传的**应用镜像上限为 6 MiB（`0x600000`）**，分区剩余空间留作余量。模板不保留 `cardid` 分区，但协议 4 会保留旧玩法声明的该分区；蓝牙广播名由 Wi-Fi STA MAC 地址生成。

只上传经过验证的合并镜像 `build/FoloToy-AI-Passport-full.bin`。镜像必须包含 bootloader、带有效 MD5 的分区表，以及从 `0x10000` 开始的应用；文件字节范围必须在 `netcfg` 之前结束，不能包含 Wi-Fi 凭据或 Recovery 代码。协议 4 支持独立资源分区，见下文。

小程序直接通过蓝牙连接设备、读取 Wi-Fi 列表并下发密码，无需设备验证码或系统蓝牙 PIN。Recovery 将配置保存在 `netcfg`，保持蓝牙开启，接收直接 HTTPS 地址、文件长度和 SHA-256，通过 Wi-Fi 流式下载并校验完整文件及应用镜像，然后重启。下载地址必须返回 HTTP 200、准确的 Content-Length 和可信 TLS 证书；暂不支持重定向或分块传输。设备处于 Recovery 时，附近的蓝牙客户端也可以下发 Wi-Fi 配置和安装指令，因此不要在不可信手机附近长时间停留在 Recovery。

社区玩法自身不必实现 BLE 或 Wi-Fi。正常安装不会覆盖 Recovery，但 ESP32-C3 上运行的软件仍可直接写 Flash，分区布局并非硬件写保护。社区玩法也能读取已保存的 Wi-Fi 凭据。

## 构建与安装

```bash
./tools/validate.sh --firmware
idf.py -C recovery build
python3 tools/build_recovery_bundle.py --application build/FoloToy-AI-Passport-full.bin
```

输出的 `build/FoloToy-AI-Passport-Recovery-FirstBoot-full.bin` 包含 bootloader 和 Recovery，应用及 Wi-Fi 配置分区留空。从 `0x0` 刷入后，屏幕应直接显示等待小程序下发的 Recovery 页面。已安装玩法的设备应由小程序安装社区固件；从 `0x0` 重刷首刷整包会清空已安装玩法和保存的 Wi-Fi。

## Recovery 协议 4 安装

协议 4 读取固件原始分区表，一并安装主应用、NVS、OTA 槽和资源分区。
位于 `0x6B8000` 以下的分区尽量保留原地址，超出范围的数据分区按名称迁移。
直接使用固定 Flash 地址的应用需要单独检查。主应用仍限制为 6 MiB；
合并文件可以达到 8 MiB，但应用和资源分区必须能够放入可用空间。
安装时清空 OTA 选择记录，确保首先启动新装的 factory 应用。
不会安装源文件中的引导程序和 Recovery。

Recovery 会把文件下载两遍。第一遍不写 Flash，只校验整个文件的 SHA-256、合并镜像中的分区表，
以及应用的段头、校验和与附加哈希，并算出应用的实际大小。全部通过后才写入安装标记，
按应用实际大小（而不是整个分区）擦除应用区并擦除其他目标分区，再下载第二遍写入。
因此链接错误、文件不完整或被篡改时，已安装的应用不会被动到。
进度 0–39% 为校验阶段，40–99% 为写入阶段。安装进行中会拒绝重启命令。

`0x6B8000` 保存安装进行中标记，`0x6B9000` 保存原分区表备份。
只要标记存在，引导程序就进入永久 Recovery。安装中断后恢复原分区表，
允许重新安装，但不代表能够回滚已覆盖的主应用。
只有完整文件 SHA-256、应用校验、分区表写入及回读全部成功后才清除标记。
保留 `netcfg` 和永久 Recovery。

旧 Recovery 需要通过 USB 连同引导程序一起更新。不能仅凭文件大小保证运行兼容。
当前口袋诗卷应用超过 6 MiB 限制，需要重新构建精简版本。
