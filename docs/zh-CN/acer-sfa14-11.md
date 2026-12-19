# 宏碁 SFA14-11 实机基线

2026-12-19 在一台 X1E-78-100、32 GB、1 TB 机器上实测，内置 NVMe 可启动 macOS 27.3（26C62）。保留 Adreno 加速，采用 GOP 时序和 sRGB，修正了只有指针可见时的主帧行跨度。经 USB 集线器接入的 ESP32 键鼠可操作桌面。WCN7850 连接 5 GHz 后，IPv4 和 IPv6 的 HTTPS 测试均返回 200。重启登录后自动重新联网。内置键鼠的可靠性、睡眠唤醒和漫游仍待验证。

[适配里程碑与自动化边界](../../MILESTONES.md)记录开发优先级、上游对照和阶段验收条件。以下说明适用于 `acer/sfa14-11` 的 `7e496e6` 实机基线。

## 启动与回退

[UniXNU 菜单](../../config/acer-sfa14-11.toml)默认第四项使用 `Payloads/acer.macho`。第三项使用原有的 `Payloads/kc-x1e.macho` 及配套文件，保留无 Wi-Fi 的桌面。两个入口都临时跳过会卡住的 UserAccountUpdater，仍需正常登录。升级前应复核此设置。菜单包含放宽系统保护的实验性启动参数，仅供测试机使用。

## 在 macOS 上重建

沿用已准备的 Xcode、Python 3、DroidVM、refs、legacy DEVELOPMENT 内核和段布局，以及对应 26C62 的 `build/efi/kc-x1e.macho.trustcache`。Ath12kWifi 使用 `61c3fac` 和仓库补丁，准备步骤见 [prepare-ath12k.sh](../../tools/stage5-wifi/prepare-ath12k.sh)。已生成的驱动对象会复用。

将 `DVM_DIR`、`X1E_MACHINE_ENV`、`X1E_QCOM_FW_DIR`、`X1E_WIFI_FW_DIR` 设为绝对路径，分别指向 DroidVM、本机配置、含宏碁子目录的 Qualcomm 固件目录和含 amss.bin、m3.bin、board-2.bin 的无线固件目录。磁盘写入仅适用于已核对的 APFS 和 iSC 分区边界。

运行 `bash tools/acer-sfa14-11/build.sh`。脚本验证显示驱动和启动文件，生成 `build/acer-sfa14-11/Payloads/acer.macho` 及 .adt、.trustcache、.gpuaddon。它不会部署文件或生成第三项的回退包。首次联网依赖系统内已安装的 supplicant 服务。机器标识、固件、系统文件和连接凭据均保留在 Git 之外。
