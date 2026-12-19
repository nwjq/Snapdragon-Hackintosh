# 宏碁 SFA14-11 实机基线

2026-12-19 在一台 X1E-78-100、32 GB、1 TB 机器上实测，内置 NVMe 可启动 macOS 27.3（26C62）。保留 Adreno 加速，采用 GOP 时序和 sRGB，修正了只有指针可见时的主帧行跨度。经 USB 集线器接入的 ESP32 键鼠可操作桌面。WCN7850 连接 5 GHz 后，IPv4 和 IPv6 的 HTTPS 测试均返回 200。重启登录后自动重新联网。内置键鼠的可靠性、睡眠唤醒和漫游仍待验证。

## 独立维护目标

[宏碁版](https://github.com/nwjq/Snapdragon-Hackintosh)以 SFA14-11 能独立日常使用为目标。开发分支为 `acer/sfa14-11`，实机基线为 `7e496e6`。允许长期保留机型差异。按需选取上游修复，逐项验证，无需保持版本一致或将全部修改合回上游。

以下是验收目标，尚未全部通过。

1. **内置输入**。断开外接键鼠后分别验证冷启动和重启。分开记录 GRUB 菜单按键、Ubuntu 输入、macOS 登录和桌面。测试大小写锁定、连续打字、触控板点击与滚动。上游 `1c3b228` 的锁顺序修复只涉及 macOS 驱动，不能解释 GRUB 失灵。
2. **日常使用**。核对系统时间和 APFS 可用容量。验证正常首次登录、Metal 应用、亮度、音频、电池与充电、蓝牙、摄像头、外接显示和各 USB 端口。分别记录可用功能和限制。
3. **稳定性与恢复**。反复验证合盖唤醒、无线重连和长时间负载。保留可启动的回退项，验证升级失败后能恢复桌面并访问原有数据。

## 启动与回退

[UniXNU 菜单](../../config/acer-sfa14-11.toml)默认第四项使用 `Payloads/acer.macho`。第三项使用原有的 `Payloads/kc-x1e.macho` 及配套文件，保留无 Wi-Fi 的桌面。两个入口都临时跳过会卡住的 UserAccountUpdater，仍需正常登录。升级前应复核此设置。菜单包含放宽系统保护的实验性启动参数，仅供测试机使用。

## 在 macOS 上重建

沿用已准备的 Xcode、Python 3、DroidVM、refs、legacy DEVELOPMENT 内核和段布局，以及对应 26C62 的 `build/efi/kc-x1e.macho.trustcache`。Ath12kWifi 使用 `61c3fac` 和仓库补丁，准备步骤见 [prepare-ath12k.sh](../../tools/stage5-wifi/prepare-ath12k.sh)。已生成的驱动对象会复用。

将 `DVM_DIR`、`X1E_MACHINE_ENV`、`X1E_QCOM_FW_DIR`、`X1E_WIFI_FW_DIR` 设为绝对路径，分别指向 DroidVM、本机配置、含宏碁子目录的 Qualcomm 固件目录和含 amss.bin、m3.bin、board-2.bin 的无线固件目录。磁盘写入仅适用于已核对的 APFS 和 iSC 分区边界。

运行 `bash tools/acer-sfa14-11/build.sh`。脚本验证显示驱动和启动文件，生成 `build/acer-sfa14-11/Payloads/acer.macho` 及 .adt、.trustcache、.gpuaddon。它不会部署文件或生成第三项的回退包。首次联网依赖系统内已安装的 supplicant 服务。机器标识、固件、系统文件和连接凭据均保留在 Git 之外。
