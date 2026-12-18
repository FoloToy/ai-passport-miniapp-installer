<p align="right">
  <strong>简体中文</strong> · <a href="AGENTS.md">English</a>
</p>

# AI Agent 仓库规范

本文是本仓库 AI 辅助工作的唯一必读入口。根据下方路由表读取当前任务所需文档，不要默认加载全部 README。

## 项目与安全基线

- 目标平台：ESP32-C3、8 MB Flash、无 PSRAM、ESP-IDF 5.5.3。
- 必须保持小程序与 App Wi-Fi 安装兼容：6 MiB 公开应用上限、`netcfg@0x6BC000`、永久 `recovery@0x6C0000`（上限 `0x140000`）、`cardid` 身份保管区（`0x356000` ↔ `0x6B4000`）以及开机按住上键进入 Recovery 的 bootloader hook 均为强制契约。
- 保留用户已有修改。先执行 `git status --short --branch`，不得覆盖或清理无关文件。
- 硬件事实优先级：产品规格与实测结果 → `components/bsp/include/bsp_pins.h` → BSP 头文件与实现 → 硬件指南 → README/demo。任务所需硬件细节未在这些来源中定义时，直接询问用户，不得猜测。
- 可复用板级逻辑放入 `components/bsp`；页面、状态机、动画和应用任务放入 `main`；永久无线安装器代码放入 `recovery/`。
- LVGL 非线程安全。LVGL 任务之外访问 LVGL 对象时必须持有 `bsp_lvgl_lock()`。
- 按键回调不得阻塞。音频、存储、网络等慢操作必须放入工作任务。
- demo 删除 screen 前，必须停止所有可能访问其 UI 的任务、定时器、回调和事件处理器。
- 可测试的状态机、协议、计时和布局计算应与 ESP-IDF/LVGL 解耦，并由 host tests 覆盖。
- 禁止提交凭证、设备二维码秘密、私钥、个人数据或未脱敏日志。项目文档中不要记录具体维护人员姓名。
- 所有维护中的 Markdown 默认 `.md` 路径必须为英文，简体中文使用配对的 `.zh_CN.md` 文件。两种语言必须保持一致并保留互相切换链接。

## 无线安装器（`recovery/`）与 Bootloader 约束

- **独立 Recovery 构建**：`recovery/` 是独立 ESP-IDF 工程（`idf.py -C recovery build`），目标分区位于 `0x6C0000`、大小上限 `0x140000`。必须在 `recovery/sdkconfig.defaults` 中保持 `CONFIG_SPI_FLASH_DANGEROUS_WRITE_ALLOWED=y` 以支持动态更新 `0x8000` 分区表；修改 `recovery/sdkconfig.defaults` 后需删除旧 `recovery/sdkconfig` 重新生成。
- **240×320 分带渲染（`recovery/main/ui_min.c`）**：高度 `320` 不能被 `12` 整除，最后一条带必须按剩余行数裁剪（`int rows = y + 12 > 320 ? 320 - y : 12;`），仅在 `y + rows == 320` 时更新 `drawn = version` 并在首帧完成后点亮背光；必须保留按键松手防抖（等待 `bsp_button_read_mv() >= 1900` 稳定后再响应点击），避免开机松开上键时误触发翻页。
- **字形表同步（`recovery/main/installer_glyphs.h`）**：每次修改 `recovery/main/installer_screen.c` 中的界面文案，必须使用 `tools/build_installer_art.py --font <SourceHanSansSC-Medium.otf>` 重新生成 `recovery/main/installer_glyphs.h`；缺失字符会在屏幕上静默跳过。
- **通用二维码、双区构建与运行时中英文切换（`recovery/main/installer_codes.c`、`recovery/main/installer_screen.c`、`recovery/main/ui_min.c`）**：通过 `-DPASSPORT_REGION=cn`（默认中文 + `https://ai-passport.folotoy.cn/install/<SN>`）或 `-DPASSPORT_REGION=intl`（`PASSPORT_INTL=1`，默认英文 + `https://ai-passport.folotoy.com/install/<SN>`）分别构建国内与海外安装器，严禁跨区域名泄漏。待连接二维码页按任意键可实时切换中文 / English 并持久化至 `netcfg@0x6BC000`（`ui/lang`）。屏幕引导文案中的 Tab 名称须与移动端「通行证」标签保持一致。
- **多 Wi-Fi 记忆（`recovery/main/wifi_install.c`）**：在 `netcfg@0x6BC000` 的 `list` blob 中最多保存 5 个网络，同时保持旧版 `ssid`/`password` 键与最近一次连接同步；开机优先回连信号最强的已保存网络，且不阻塞 BLE 指令。
- **Bootloader ADC1 自校准（`bootloader_components/recovery_boot_hook/recovery_boot_hook.c`）**：采样 `GPIO0`（`ADC1_CH0`）前必须先执行 ESP32-C3 SAR ADC1 零点自校准，确保在冷启动、欠压及 USB 复位场景下都能准确区分上键（`raw < 180`）与中/下键。
- **开发调试安全刷机**：将 `build/FoloToy-AI-Passport-Recovery-FirstBoot-full.bin` 刷入 `0x0` 会清空 `0x356000`（`cardid`）与 `0x6BC000`（`netcfg`）。在已烧录身份的测试机上更新时，应精准刷入 `0x6C0000`（`recovery/build/AI-Passport-Recovery.bin`），若改动了 Bootloader 或分区表再同步刷 `0x0` / `0x8000`，避免擦除设备身份。

## 按任务加载上下文

| 任务 | 修改前读取 |
| --- | --- |
| 任意代码修改 | `docs/development/ai-guide.zh_CN.md`、相关头文件和相邻实现 |
| 无线安装器 UI、二维码、Wi-Fi 或安装引擎 | `recovery/main/recovery_main.c`、`recovery/main/installer_screen.c`、`recovery/main/ui_min.c`、`recovery/main/wifi_install.c`、`recovery/main/install_engine.c` |
| Bootloader Recovery 启动钩子 | `bootloader_components/recovery_boot_hook/recovery_boot_hook.c`、`bootloader_components/recovery_boot_hook/recovery_hold.h` |
| 环境引导或缺少工具链 | `docs/development/engineering/environment-setup.zh_CN.md` |
| BSP、引脚、总线、显示、音频、电池 | `docs/hardware-design/AI_HARDWARE_DEVELOPMENT_GUIDE.zh_CN.md`、`components/bsp/include/bsp_pins.h` |
| Demo 或菜单 | `main/demo.h`、`main/main.c`、最近的 `main/demo_*.c` 实现 |
| 构建、测试、依赖、分区 | `docs/development/engineering/build-and-test.zh_CN.md`、`docs/development/engineering/ble-recovery-compatibility.zh_CN.md`、`sdkconfig.defaults`、`recovery/sdkconfig.defaults`、`partitions.csv` |
| CI 或发布 | `docs/development/ci/CI-*.zh_CN.md` 中的对应文件与 `.github/workflows/` |
| 项目开发完成 | `docs/development/release/project-completion.zh_CN.md`（再进入 `issue-suggestions` 或 `experience-pr` skill） |
| 文档 | `docs/contribution/doc-conventions.zh_CN.md`、`docs/README.zh_CN.md` |
| Commit 或 PR | `docs/contribution/commit-and-pr.zh_CN.md` |

产品概览与文档索引见 `docs/README.zh_CN.md`。详细的 AI 开发工作流（上下文建立、事实来源优先级、应用/BSP 边界、运行时规则、素材放置、交付格式）见 `docs/development/ai-guide.zh_CN.md`。Fork 专用流程见 `docs/fork-guide.zh_CN.md`，普通上游开发无需读取。

## 必须执行的验证与交付格式

迭代时运行最小相关检查，交付前运行完整门禁：

```bash
./tools/validate.sh --static    # 仓库检查 + host tests
./tools/validate.sh --firmware  # ESP-IDF 构建 + 合并镜像验证
./tools/validate.sh             # 完整门禁
idf.py -C recovery build        # 独立无线安装器构建
python3 tools/build_recovery_bundle.py --application build/FoloToy-AI-Passport-full.bin
```

完整门禁要求已激活 ESP-IDF 5.5.3 环境。不得把编译成功描述成硬件验证成功。最终交付必须分别报告：

```text
Build: PASS / FAIL / NOT RUN
Host tests: PASS / FAIL / NOT RUN
Device tests: PASS / FAIL / NOT RUN
Unverified: 仍需板卡、仪器或用户确认的事项
```

仅在用户请求或当前工作流明确要求时创建 commit 和 push。用户可见变化记录到 `docs/CHANGELOG.md` 与 `docs/CHANGELOG.zh_CN.md`；内部重构、CI 维护、拼写修复和生成文件刷新无需记录。

社区规范见 `.github/CONTRIBUTING.zh_CN.md`、`.github/CODE_OF_CONDUCT.zh_CN.md`、`.github/SECURITY.zh_CN.md` 与 `.github/SUPPORT.zh_CN.md`。
