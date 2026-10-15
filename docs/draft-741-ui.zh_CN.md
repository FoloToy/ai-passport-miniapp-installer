[English](draft-741-ui.md) · 简体中文

# 草稿 741：薄荷色安装器界面

## 来源与范围

- 官网草稿：741；父作品：592；父版本：1235。
- 上游源码：https://github.com/SHLcy/ai-passport-miniapp-installer
- 实际基线 commit：`127c56bc97b7ea85bf4bfd2b52ce4e2d80a30566`。
- 没有证据证明官网版本 1235 与此 commit 对应；该版本号不是 Git commit。
- 根据用户“界面变漂亮”的要求，修改设备恢复安装界面的视觉与说明文字。
- 本地目录独立创建，未覆盖其他项目的已有改动；未上传、未创建官网作品、未刷写设备。
- 保留 SHLcy 及 FoloToy 署名、原项目 MIT LICENSE 和全部第三方许可。
- 上游链接只用于来源记录，不是本二创版本的公开源码地址。后续使用绑定草稿 741 的授权提交同一作品；本次未使用任何发布授权。

## 已实现

奶油白底色、深墨绿标题、薄荷绿圆角状态卡；三步提示、手机／Wi-Fi／下载／校验／完成／错误图标；下载百分比与进度条；错误页使用暖红色。

覆盖 WAIT、WIFI、WIFI READY、DOWNLOAD、VERIFY、DONE、ERROR 七种现有状态。保留英文点阵字体，不新增中文字库。百分比来自原安装状态，超出范围时限制为 100%；配网与校验页面不显示虚构百分比。

不修改蓝牙协议、下载、写入、分区或启动入口。显示仍使用 240 × 24 像素缓冲区（11,520 字节），不增加全屏缓冲区或图形库。渲染器与设备驱动分离，可在主机上直接生成与固件一致的像素图。

## 构建与验证

激活 ESP-IDF 5.5.3 后，从仓库根目录执行：

```sh
idf.py -C recovery build
idf.py build
idf.py merge-bin -o FoloToy-AI-Passport-full.bin
python3 tools/verify_firmware.py build
python3 tools/build_recovery_bundle.py --application build/FoloToy-AI-Passport-full.bin --output build/AI-Passport-741-Mint-Installer-full.bin
```

主机界面测试及七状态 PPM 预览：

```sh
mkdir -p build/ui-preview
cc -std=c11 -Wall -Wextra -Werror -Irecovery/main tests/test_ui_render.c recovery/main/ui_render.c -o build/ui-preview/test_ui_render
build/ui-preview/test_ui_render build/ui-preview
```

测试涵盖 63 组状态／进度组合、整帧与条带输出一致性、底部条带边界和超范围进度。实际检查日志、校验和和最终构建信息保存在 `build/draft-741-report.json` 及 `build/validation/`。

最终交付固件为 `build/AI-Passport-741-Mint-Installer-full.bin`（完整镜像，刷写地址 0x0），不是模板演示固件。它沿用上游首次安装设计，应用和 Wi-Fi 配置留空，刷写将替换原内容。本次没有执行刷写。

## 验证限制

七状态预览来自实际 C 绘制代码，不是真机截图。未测试实际屏幕色彩、蓝牙连接、配网、Wi-Fi 下载、安装后重启或按键恢复。macOS 上 AddressSanitizer 在程序进入 main 之前发生运行库初始化卡住，已终止该次尝试；改用 UndefinedBehaviorSanitizer 运行通过，不宣称通过 ASan。
