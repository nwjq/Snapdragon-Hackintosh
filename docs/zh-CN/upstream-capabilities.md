# 上游能力探索仓库

[宏碁实测](acer-sfa14-11.md) · [产品里程碑](../../MILESTONES.md) · [按仓库查找](#按仓库查找) · [安装、恢复与指纹专题](acer-install-fingerprint.md)

这里持续收集能改善宏碁 SFA14-11 使用体验的外部实现。直接上游是 sqlsec，其他骁龙电脑、平板、手机、Linux 驱动和独立图形项目也可以提供线索。**同一仓库可以用于多个方向。** 下表的入口指向已查过的版本，仓库首页用于追踪新进展。宏碁能否采用，以本机对照结果为准。

## 从用户感受到的问题出发

| 体验 | 外部实现与源码入口 | 在宏碁上怎样判断有没有改善 |
|---|---|---|
| 滚动偶尔停一下，拖窗口跟不上手 | 联想的[翻帧与拖窗工具](https://github.com/sqlsec/Snapdragon-Hackintosh/tree/c0d3d9870e02ab16f64d8cd9a497426002b2ec89/tools/frame-pacing)和小米的[渲染对照](https://github.com/UniXNU/UniXNU-sheng/blob/358df514adf25918951b6391954964776d215315/reports/metal-upstream-rendering.md)把显示刷新、合成与命令回调分开看 | 分测 B 站页面、应用菜单、拖窗。记录输入、WindowServer 提交、GPU 完成和面板上屏时间，找出长帧发生在哪一段 |
| CPU 短操作响应慢，后台任务让风扇起转 | 联想 [12 核三簇调频](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/c0d3d9870e02ab16f64d8cd9a497426002b2ec89/tools/stage1-kc/native-display/X1EGopDisplay.cpp#L1959-L2020)区分输入与动画。一加[调整提频保持](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/190aa67ffd3069f0e4b33e0123f2e9b8c246e615/CHANGELOG.md#L47-L50)，避免后台任务抬高交互频率下限 | 分开看线程在哪个核运行、该簇升到多高频率。对照正常和省电档的首帧延迟、停止操作后降频时间、持续多核性能与温度 |
| GPU 提频后仍掉帧，轻载时耗电 | 联想 [GPU 调频](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/c0d3d9870e02ab16f64d8cd9a497426002b2ec89/tools/stage1-kc/native-gpu/X1EGpuDcvsPolicy.h)、[任务抢占](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/c0d3d9870e02ab16f64d8cd9a497426002b2ec89/tools/stage1-kc/native-gpu/X1EAdrenoPreempt.h)与[空闲休眠](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/c0d3d9870e02ab16f64d8cd9a497426002b2ec89/tools/stage1-kc/native-gpu/X1EGpuSlumberPolicy.h) | 联想的 90 Hz 每帧约 11.11 ms，宏碁 120 Hz 只有 8.33 ms。分别查排队、实际执行、等待上屏和空闲驻留，按 60/120 Hz 验证 |
| 首次打开网页卡，重开后改善 | [NativeMetal 管线与缓存](https://github.com/UniXNU/NativeMetal/tree/24d15979cf470f90b312c2c5db42f41a80638e0b)和联想[沙盒着色器缓存](https://github.com/sqlsec/Snapdragon-Hackintosh/commit/58a32e12619df53e94971497cb0e5ca770ee2eee) | Safari 与 Chrome 分别测首次编译、重启后缓存命中、首次滚动长帧。宏碁已发现两者缓存写入条件不同，见[实测 F03](acer-sfa14-11.md#12-月-21-日用户体验反馈) |
| 整机偶发停顿、发热，空闲仍忙 | 一加[背光写入与后台唤醒修复](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/190aa67ffd3069f0e4b33e0123f2e9b8c246e615/CHANGELOG.md#L72-L76)发现重复亮度请求占住共享线程，存储完成通知也被拖慢 | 将卡顿时间与亮度变化、磁盘延迟、GPU 和无线轮询对齐。用固定亮度复验，再决定是否改动对应驱动 |
| 浏览器绿屏、视频 CPU 占用高 | 联想 [VideoToolbox 接口](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/c0d3d9870e02ab16f64d8cd9a497426002b2ec89/tools/stage1-kc/native-video/X1EVideoParavirt.h)与 [VPU 解码](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/c0d3d9870e02ab16f64d8cd9a497426002b2ec89/tools/stage1-kc/native-video/X1EVpu33Decoder.h) | 核对实际编码、分辨率、硬解增量和输出画面。比较单路、多标签、动态壁纸与睡醒后播放，分别看丢帧和音画同步 |
| 待机掉电、唤醒闪屏或断网 | 联想[处理器下线讨论](https://github.com/sqlsec/Snapdragon-Hackintosh/pull/29)、一加 [RTC 唤醒](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/190aa67ffd3069f0e4b33e0123f2e9b8c246e615/kernel/patches/xnu-12377.121.6/local/arm64-feed-the-s2idle-watchdog-from-the-PMIC-RTC-alarm.patch)、小米[睡眠](https://github.com/UniXNU/UniXNU-sheng/blob/358df514adf25918951b6391954964776d215315/reports/macos-sleep-wake.md)和[联网恢复](https://github.com/UniXNU/UniXNU-sheng/blob/358df514adf25918951b6391954964776d215315/reports/macos-wifi-wake.md) | 分层读处理器 APSS、平台 AOSD/CXSD 和 DDR 驻留。另记首次稳定画面、首个联网请求、键鼠恢复和真实掉电 |
| 外屏断开、扩展坞或 USB 设备丢失 | [宏碁同型号 Linux 设备树](https://github.com/Ratizux/linux-device-acer-sfa14-11)、联想 [USB4 代码](https://github.com/sqlsec/Snapdragon-Hackintosh/tree/c0d3d9870e02ab16f64d8cd9a497426002b2ec89/tools/stage1-kc/native-usb4)和一加[中断路由案例](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/190aa67ffd3069f0e4b33e0123f2e9b8c246e615/CHANGELOG.md#L17-L18) | 先核对实际端口、控制器和供电路径，分开记录 DP 显示、USB 枚举、睡眠恢复以及是否触发重置 |
| 新机建号、重装、升级、指纹解锁 | [安装、恢复与指纹专题](acer-install-fingerprint.md)对照多种系统盘布局、账户流程及指纹实现 | 分开验收保留数据修复、清空重装、首次管理员登录、传感器识别与锁屏授权 |

**怎样比较流畅度。** 固定供电、分辨率、刷新率和前台窗口，交替测试改动前后。用相同轨迹和输入频率，区分持续滚动、列表触顶和静止重绘。保留长帧，报告帧间隔 P99、最慢 1% 和最长连续停顿，同时看温度与风扇。只看平均帧率会漏掉用户最容易感到的卡顿。

## 按仓库查找

| 仓库 | 持续关注的方向 |
|---|---|
| [sqlsec/Snapdragon-Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh) · [项目站](https://apple.sqlsec.com/) | 同款 X1E-78-100 的 CPU、GPU、视频、音频、NPU、Wi-Fi、USB4、外屏与电池。对标时先看[跑分条件](https://github.com/sqlsec/Snapdragon-Hackintosh/blob/c0d3d9870e02ab16f64d8cd9a497426002b2ec89/docs/zh-CN/benchmarks.md)，也查[未合入的改动](https://github.com/sqlsec/Snapdragon-Hackintosh/pulls) |
| [Ratizux/linux-device-acer-sfa14-11](https://github.com/Ratizux/linux-device-acer-sfa14-11) · [Linux 高通平台](https://github.com/torvalds/linux/tree/master/arch/arm64/boot/dts/qcom) | 同型号硬件连接、设备树与端口差异。电源管理可交叉参考[同芯片 Surface 的驻留记录](https://lists.openwall.net/linux-kernel/2026/10/20/465) |
| [UniXNU/UniXNU](https://github.com/UniXNU/UniXNU) · [设备列表](https://unixnu.com/zh/devices/) | ARM64 启动、XNU 平台支持、运行时组件与各机型移植入口 |
| [UniXNU/NativeMetal](https://github.com/UniXNU/NativeMetal) · [UniXNU/AdrenoMetal](https://github.com/UniXNU/AdrenoMetal) | 着色器编译、缓存、命令提交、同步、显示合成与渲染正确性。按机型仓库实际引用的版本追溯改动 |
| [yzddmr6/onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos) | [硬件模块索引](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/190aa67ffd3069f0e4b33e0123f2e9b8c246e615/docs/ARCHITECTURE.md#L231-L246)、CPU 调频、温控、GPU 恢复、触控延迟、存储、充电、安装和更新 |
| [UniXNU/UniXNU-sheng](https://github.com/UniXNU/UniXNU-sheng) | 小米平板 6S Pro 的[实测报告](https://github.com/UniXNU/UniXNU-sheng/tree/main/reports)，覆盖图形、休眠、联网、音频与输入。区分 macOS 和 iPadOS 的结果 |
| [lenzhang/UniXNU-xiaomipad8pro](https://github.com/lenzhang/UniXNU-xiaomipad8pro) · [iOSNJBrepo/macOS-uke](https://github.com/iOSNJBrepo/macOS-uke) | 小米平板 8 Pro 与 7 的高刷、触控、登录输入、图形适配进度和系统盘制作 |
| [Snapintosh/Snapintosh](https://github.com/Snapintosh/Snapintosh) · [Snapintosh/air2ir3](https://github.com/Snapintosh/air2ir3) | 华硕 X2 Elite 的虚拟化方案、Adreno 编译器、IOGPU 接口和启动测试。与宏碁原生驱动分开评估 |
| [mccding/UniXNU-xiaomipad6spro](https://github.com/mccding/UniXNU-xiaomipad6spro) · [Droid-VM/macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM) | 跨平台构建、多系统启动、内核集合与系统映像准备 |
| [libfprint](https://gitlab.freedesktop.org/libfprint/libfprint) | 按宏碁实际 USB 型号追踪生物识别驱动，再参考其他设备的 macOS 授权集成 |

## 如何补充新发现

遇到新问题，先从现象找相似实现，再核对芯片、外设、系统版本和测试条件。找到有用的改动就补上仓库、具体提交或报告、它改善了什么、宏碁如何验证。失败的对照也值得保留。专题变长再单独拆页，实机结果回写[宏碁实测](acer-sfa14-11.md)，产品范围以[里程碑](../../MILESTONES.md)为准。
