# 宏碁 SFA14-11 实机基线

2026-12-19 在一台 X1E-78-100、32 GB、1 TB 机器上实测，内置 NVMe 可启动 macOS 27.3（26C62）。保留 Adreno 加速，采用 GOP 时序和 sRGB，修正了只有指针可见时的主帧行跨度。经 USB 集线器接入的 ESP32 键鼠可操作桌面。WCN7850 连接 5 GHz 后，IPv4 和 IPv6 的 HTTPS 测试均返回 200。重启登录后自动重新联网。内置键鼠的可靠性、睡眠唤醒和漫游仍待验证。

[产品里程碑](../../MILESTONES.md) · 本页记录 `acer/sfa14-11` 的 `7e496e6` 实机基线。

## 启动与回退

[UniXNU 菜单](../../config/acer-sfa14-11.toml)默认第四项使用 `Payloads/acer.macho`。第三项使用原有的 `Payloads/kc-x1e.macho` 及配套文件，保留无 Wi-Fi 的桌面。两个入口都临时跳过会卡住的 UserAccountUpdater，仍需正常登录。升级前应复核此设置。菜单包含放宽系统保护的实验性启动参数，仅供测试机使用。

## 在 macOS 上重建

沿用已准备的 Xcode、Python 3、DroidVM、refs、legacy DEVELOPMENT 内核和段布局，以及对应 26C62 的 `build/efi/kc-x1e.macho.trustcache`。Ath12kWifi 使用 `61c3fac` 和仓库补丁，准备步骤见 [prepare-ath12k.sh](../../tools/stage5-wifi/prepare-ath12k.sh)。已生成的驱动对象会复用。

将 `DVM_DIR`、`X1E_MACHINE_ENV`、`X1E_QCOM_FW_DIR`、`X1E_WIFI_FW_DIR` 设为绝对路径，分别指向 DroidVM、本机配置、含宏碁子目录的 Qualcomm 固件目录和含 amss.bin、m3.bin、board-2.bin 的无线固件目录。磁盘写入仅适用于已核对的 APFS 和 iSC 分区边界。

运行 `bash tools/acer-sfa14-11/build.sh`。脚本验证显示驱动和启动文件，生成 `build/acer-sfa14-11/Payloads/acer.macho` 及 .adt、.trustcache、.gpuaddon。它不会部署文件或生成第三项的回退包。首次联网依赖系统内已安装的 supplicant 服务。机器标识、固件、系统文件和连接凭据均保留在 Git 之外。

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
| B03 | 通过 | ESP32 复制粘贴后得到两个连续的 `Arc-Test-33`，切到磁盘工具再切回。大小写锁定按住 22 毫秒时未切换，改为 240 毫秒后两次输入结果为 `ABCabc`。 |
| D04 | 通过 | 用 Command + 空格搜索，分别找到本地 AcerMilestone.txt、磁盘工具和系统设置。 |
| D11 | 通过 | 在预览中逐一打开并检查全屏 1360×779、Safari 窗口 1436×797（含阴影）和截图工具框选的 1020×585 区域。 |

### 尚未通过的检查

- B13 已将太平洋时区改为上海，网络校时开启，与控制端相差不到一秒。待断网冷启动。
- B02、B05 系统已枚举 I²C 键盘和触控板，尚未验证实键、手势和连续操作。
- F01 当前 CoreGraphics 仅报告 1360×779、60 Hz 一个模式。启动日志对应每行 5440 字节，尚未显示 2560×1600。
- I01、I14 手动开启电池与 SMC 后读到外部供电、电量 100%、循环 1 次。系统提示建议维修，最大容量百分比缺失，健康状态仍需核查。
