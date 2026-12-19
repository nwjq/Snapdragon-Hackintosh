# 宏碁 SFA14-11 实机基线

2026-12-19 在一台 X1E-78-100、32 GB、1 TB 机器上实测，内置 NVMe 可启动 macOS 27.3（26C62）。保留 Adreno 加速，采用 GOP 时序和 sRGB，修正了只有指针可见时的主帧行跨度。经 USB 集线器接入的 ESP32 键鼠可操作桌面。WCN7850 连接 5 GHz 后，IPv4 和 IPv6 的 HTTPS 测试均返回 200。重启登录后自动重新联网。内置键鼠的可靠性、睡眠唤醒和漫游仍待验证。

[产品里程碑](../../MILESTONES.md) · 本页记录 `acer/sfa14-11` 的 `7e496e6` 实机基线。

## 启动与回退

[UniXNU 菜单](../../config/acer-sfa14-11.toml)默认第六项 `acer-time` 使用 `Payloads/acer-time.macho` 和 `Drivers/DarwinBoot-rtc.efi`。第七项使用相同内核并关闭 Wi-Fi，供断网检查。第五项 `acer-daily` 使用上一版 `Payloads/acer-hid.macho`。三项均保留 Adreno，开启电池上报，允许后台任务调度服务 dasd 和偏好迁移程序 UserAccountUpdater 启动。

保留第四项原有的联网桌面 `Payloads/acer.macho` 和第三项无 Wi-Fi 的 `Payloads/kc-x1e.macho`。这两个回退入口都跳过偏好迁移，仅用于救援。菜单包含放宽系统保护的实验性启动参数，仅供测试机使用。

## 在 macOS 上重建

沿用已准备的 Xcode、Python 3、DroidVM、refs、legacy DEVELOPMENT 内核和段布局，以及对应 26C62 的 `build/efi/kc-x1e.macho.trustcache`。Ath12kWifi 使用 `61c3fac` 和仓库补丁，准备步骤见 [prepare-ath12k.sh](../../tools/stage5-wifi/prepare-ath12k.sh)。已生成的驱动对象会复用。

将 `DVM_DIR`、`X1E_MACHINE_ENV`、`X1E_QCOM_FW_DIR`、`X1E_WIFI_FW_DIR` 设为绝对路径，分别指向 DroidVM、本机配置、含宏碁子目录的 Qualcomm 固件目录和含 amss.bin、m3.bin、board-2.bin 的无线固件目录。磁盘写入仅适用于已核对的 APFS 和 iSC 分区边界。

时间修复要求重新编译应用了仓库补丁的 DarwinBoot 和 ArmDTPlatform，并重新链接分段内核。只换启动菜单不会生效。构建引导程序见 [build-unixnu-efi.sh](../../tools/build-unixnu-efi.sh)。默认从 `build/efi/DarwinBoot.efi` 读取，也可用 `ACER_DARWINBOOT` 指定编译产物。

运行 `bash tools/acer-sfa14-11/build.sh`。脚本验证显示驱动和启动文件，在 `build/acer-sfa14-11` 下生成 `Drivers/DarwinBoot-rtc.efi`、`Payloads/acer-time.macho` 及 .adt、.trustcache、.gpuaddon。它不会部署文件或生成第三至第五项的回退包。首次联网依赖系统内已安装的 supplicant 服务。机器标识、固件、系统文件和连接凭据均保留在 Git 之外。

## 2026-12-19 第一轮实测

### B11 容量与 E22 磁盘工具

**通过。** 26C62 原镜像的 APFS 容器只有 94,107,000,832 字节。p2 已占满预定范围，常规 `diskutil apfs resizeContainer` 报 -69519。实机按现有 NVMe 驱动的 `x1e-apfs-grow` 请求直接扩展容器，未改 GPT。扩容后容器和 p2 均为 1,006,344,601,600 字节，数据卷可用约 909 GiB。磁盘工具显示 1.01 TB，16 MiB 样本在数据卷和挂载的测试映像间比对一致，压缩映像校验和推出成功。

[在线扩容工具](../../tools/acer-sfa14-11/grow-apfs.m)适用于这台机器的 26C62 原始镜像和既定 p2 边界。控制端在仓库根目录构建。

```sh
mkdir -p build/acer-sfa14-11
xcrun clang -fobjc-arc -arch arm64 -mmacosx-version-min=14 -framework Foundation -framework IOKit \
  tools/acer-sfa14-11/grow-apfs.m -o build/acer-sfa14-11/grow-apfs
```

将可执行文件传到宏碁。在宏碁运行 `./grow-apfs` 查看容量。仅原镜像未扩容时执行 `sudo ./grow-apfs --grow`。已扩满时直接返回。首次扩容使用同一请求的诊断版，整理后的工具已在扩满的实机上复验查询和重复执行。

### E01 Safari 浏览

**通过。** 初始镜像中的 Preboot/Cryptexes/App 和 OS 两个根目录权限为 0700，普通用户无法访问 Safari。仅将这两个目录改成 0755 后，普通账户成功打开 Safari。实测同时打开苹果网站和本地测试页，提交表单值 `SFA14-E01`，前进、后退均能切换查询状态，滚动到第二屏时页面记录纵向偏移 559。

在宏碁上以普通账户运行 [check-cryptexes.sh](../../tools/acer-sfa14-11/check-cryptexes.sh) 检查访问。遇到相同问题时用 `sudo bash check-cryptexes.sh --repair` 修复，再切回普通用户复查。脚本仅修复此构建中这两处目录权限，不递归修改内容。

### 联网和桌面操作

| 编号 | 结果 | 现场证据 |
|---|---|---|
| A05、G07 | 通过 | 菜单栏主动切网，5180 → 2437 → 5180 MHz。两次切换后均有 DHCP 地址，直连苹果中文网站 HTTPS 返回 200。 |
| A01 | 通过 | 外置物理磁盘数为 0。电源键冷启动，ESP32 从离线切到启动键盘再到系统键盘，未发选单按键，远程确认 loginwindow 和 SecurityAgent 已启动。 |
| A02 | 通过 | 第六项开机输入密码后打开访达，实测搜索窗口为 920×464。 |
| A03 | 通过 | ESP32 外接键盘导航 GRUB 和 UniXNU，登录后输入 `Acer-A03xyz`，退格三次后读回 `Acer-A03`。 |
| A07 | 通过 | 从桌面苹果菜单选择关机，确认电源灯熄灭且 HID 离线。短按电源键后，系统自动回到登录页并能再次进入桌面。 |
| A08 | 通过 | 登录页选择重新启动，ESP32 依次记录离线、启动键盘和系统键盘状态。自动返回登录页，无需强制断电。 |
| A06 | 通过 | 重启后未手动选网，登录时自动连接 5180 MHz 网络，DHCP 正常，直连网页返回 200。 |
| B03 | 通过 | ESP32 复制粘贴后得到两个连续的 `Arc-Test-33`，切到磁盘工具再切回。大小写锁定按住 22 毫秒时未切换，改为 240 毫秒后两次输入结果为 `ABCabc`。 |
| D04 | 通过 | 用 Command + 空格搜索，分别找到本地 AcerMilestone.txt、磁盘工具和系统设置。 |
| D10 | 通过 | 在新账户添加简体拼音，用 Control + 空格切换。选词后从文本编辑读回 `中文，测试。Mac,OK.`，从 Safari 地址栏读回 `输入法！ABC?`。 |
| E24 | 通过 | 搜索 Appearance 切至深色，退出并重开系统设置后窗口仍为深色，用户偏好值为 Dark。测完已切回浅色。 |
| D11 | 通过 | 在预览中逐一打开并检查全屏 1360×779、Safari 窗口 1436×797（含阴影）和截图工具框选的 1020×585 区域。 |

### 尚未通过的检查

- B02、B05 系统已枚举 I²C 键盘和触控板，尚未验证实键、手势和连续操作。
- F01 当前 CoreGraphics 仅报告 1360×779、60 Hz 一个模式。启动日志对应每行 5440 字节，尚未显示 2560×1600。
- I01、I14 第五项启动时已自动上报电量，首次手动开启电池与 SMC 后读到外部供电、电量 100%、循环 1 次。系统提示建议维修，最大容量百分比缺失，健康状态仍需核查。

### B01 首次登录排查

恢复 UserAccountUpdater 后登录再次卡住。分别对迁移进程、ScreenTimeUAUTool 和 ScreenTimeSettingsAgent 取样，定位到迁移插件等待子进程，设置代理又在等待后台任务调度。此时 launchd 每 10 秒尝试启动一次 dasd，内核按旧启动参数拒绝执行。仅在本次启动卸载这个排队的任务后，系统日志明确记录迁移成功退出，随即启动 Finder 和 Dock。

第五项从禁用列表中同时移除 UserAccountUpdater 和 dasd，避免手动干预。内置键盘另合入上游 1c3b228，解决大小写指示灯与输入报告互相等待的问题。控制端 ThreadSanitizer 并发测试通过。

第五项上机后，启动参数与内置盘菜单校验结果一致。dasd 首次启动即保持运行，电池自动上报电量，内置键盘和触控板均完成 I²C 枚举。新建标准账户时，系统日志显示创建首个 SEP 凭据失败，用户记录和主目录已生成，尚未保存本地登录凭据。为这个空账户按镜像建号方式初始化本地密码后，正常验证成功。未复制其他账户的偏好或首次设置状态。

**B01 部分通过。** 新账户首次输入密码后约 5 秒，12:28:03.366 的 loginwindow 日志记录 `UAU exited with success`。未禁用迁移程序，未改写迁移状态。随后设置向导启动，期间无线从已连接变为未关联。首次丢失远程连接后重启，第二次由控制端部署的临时网络监测恢复连接，向导从辅助功能页继续。

最后一页提交后，12:36:21 系统发出桌面就绪通知，12:36:22 向导记录 `Buddy is ready to exit`，但界面仍然停在最后一页，退出动画在等下一帧。此时结束向导进程触发了注销，不能作为自动修复。再次输入密码即直接进入桌面，能在文本编辑里输入测试文本。仍需让首次向导自行退出并避免中途掉线。

### B13 断网时钟

原平台驱动使用固定起点。GRUB 的 `date` 实测固件保存的日期也早了约 14 天。先在宏碁 GRUB 命令行按 UTC 校准，重启再读，和控制端相差约一秒。固件用 UTC，系统时区选上海。若更换机器，先执行 `date` 确认。确需校准时用 `date YYYY-MM-DD HH:MM:SS` 输入当前 UTC，再用 `date` 复查。

第六、第七项启用 `x1e-efi-clock=1`。引导程序在退出固件服务前读取时钟，传递 `x1e-efi-secs` 和供诊断的 `x1e-efi-zone`。平台首次读取日历时间时采用这个秒数。固件日期无效或使用旧引导程序时保留原有起点。此实现只读取固件，联网校时不会写回固件。

**通过。** 断电再开机，选择第七项，Wi-Fi 驱动关闭。控制端 12 月 19 日 12:52:23，宏碁登录页显示 12 月 19 日星期六 12:52。随后从登录页的电源菜单重启，未人为选项，自动进入第六项。读取到固件秒数 1797656008、时区字段 0。网络时间开启，控制端和宏碁同秒读数均为 1797656056，timed 已执行网络校时，5 GHz 直连测试返回 200。

### F06 Metal 渲染和回调

引入上游 [#20](https://github.com/sqlsec/Snapdragon-Hackintosh/pull/20) 并重建 NativeAdrenoMetalV2。按[上游测试](../../tools/stage4-native-metal/probes/metal-output.md)在同一台宏碁的 26C62 上替换插件，替换前后三组程序各独立运行三次。下表列出每次结果，计时列给出三次范围。

| 测试 | 原插件 | 新插件 |
|---|---|---|
| 从单层切到两个 32 层目标 | 每个目标 32/32 层、32768/32768 像素出错 | 两个目标均为 0 层、0 像素出错 |
| 共享表面写后通知 | 90/90 次提前 | 0/90 次提前，强制可见性检查通过 |
| 提交等待 | 8/8 次超时，435–442 毫秒 | 0/8 次超时，0.497–0.503 毫秒 |

在新插件上单进程关闭回调顺序修复，提前通知回到 90/90。调度回调提前本身符合 Metal 规范，本测试针对插件的额外顺序保证。尚未据此判定 F06 全部通过。

### E04 照片和 F06 扩展像素格式

**部分通过。** 宏碁 26C62 原先打开照片就因 `CAMetalLayerInvalid` 退出。合入上游 [#10](https://github.com/sqlsec/Snapdragon-Hackintosh/pull/10) 后仍复现，原策略只匹配 26C60。增加 26C62 的显式匹配，保留应用范围限制。构建插件时需启用 `X1E_PHOTOS_XR=1`，安装后重启使 WindowServer 和照片共同加载。控制端策略测试 8 组通过，宏碁复跑上表三组程序各三次，错误、提前回调与超时仍为零。

在照片中导入两张本机 HEIC 样图，可查看原图，将 6016 × 6016 的样图裁为 16∶9，导出 JPEG 后用 sips 读得 6016 × 3384。返回图库显示有两张照片，但缩略图区仍然空白。保留 E04 和 F06 待复验。
