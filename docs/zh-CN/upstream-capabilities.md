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

## 对照 Windows 的低功耗做法

12 月 22 日从本机固件表（DSDT）和原厂电源驱动的配置里读出，只记录事实。**下表右列是配置写明的动作，不是实测瓦数**。

| 部件 | macOS 静止时的读数 | Windows 配置的空闲动作 |
|---|---|---|
| 5 个 USB 控制器 | 时钟和供电域全部开着 | 设备睡下就关时钟，撤掉内存带宽和核心电压票。彻底关闭时再断供电域和稳压器 |
| 固态盘 PCIe | 时钟全开 | 系统只投 1 MB/s，8 GB/s 投在 PCIe 硬件名下，由链路硬件控制 |
| 总线投票 | 都由系统处理器投 | 分成系统、显示、PCIe 三个投票方 |
| USB 和显示用稳压器 | 改过自动和强制高功率，差别不稳定 | 工作时用高功率模式，空闲时切低功耗模式 |

逐项在 macOS 上试过，整机功耗取 40–60 秒中位数，两次基准之间本身会漂移约 0.3 W：

| 试验 | 结果 | 结论 |
|---|---|---|
| 核心电压 CX 票从 0x140 逐档降到 0x40 | 7.08、7.09、6.81、7.00、7.00 W | 能稳定运行，没有可测的省电 |
| 视频和相机的 MXC 票降到 0x40 | 6.78、6.88 W，标称档 6.77 W | 排除 |
| 主降压器自动模式对强制高功率 | 6.53/6.87、6.93/7.29、6.75/6.25 W | 第三轮相反，不能算省电 |
| 内存请求 200 MHz 对 768 MHz | 6.72/6.70、6.23/6.39 W | 最多约 0.15 W，不是大头 |

**内存频率驻留可以直接读。** 向常开处理器发 `{class: ddr, action: freqsync}` 后，读 0x0c3f00b8 的统计表，做法参考 [Linux qcom_stats](https://github.com/torvalds/linux/blob/master/drivers/soc/qcom/qcom_stats.c)。静止时约 70% 在 768 MHz，20% 在 1555 MHz，5–14% 在 3686 MHz，从未进入 200、547 MHz 或内存低功耗状态。请求 200 MHz 时仍停在 768 MHz，说明另有投票方。

**静止功耗账本。** 正式版 m252，最低亮度，停充，每项测两轮：

| 状态 | 第一轮 | 第二轮 |
|---|---|---|
| 基准 | 刚登录，后台未静，不采用 | 6.92 W |
| 停 NPU 服务 | 6.76 W | 6.86 W |
| 关无线 | 5.76 W | 6.04 W |
| 只熄屏 | 6.14 W | 5.97 W |
| 关无线并熄屏 | 5.25 W | 5.17 W |

无线约 0.7 W，屏幕约 0.6 W。两者都关掉仍有约 5.2 W，其中大部分在芯片平台和外设，是下一步要查的地方。

### 同机 Windows 实测与差距（12 月 22–23 日）

两边都用 120 Hz、最低亮度、无线连着、插电停充，读同一套固件能量计，电池电流都是 0。

| 场景 | Windows | macOS 12 月 22 日 | macOS 现在 |
|---|---|---|---|
| 静止 | 4.1–5.0 W | 6.5–6.9 W | 5.8–6.6 W |
| 滚动同一网页 | 4.5–5.5 W（Edge，120 帧不掉） | 15.4 W | 8.3–8.6 W（Chrome，120 帧不掉） |
| 连续打字 | 5.3 W | 未测 | 约 6.5–6.7 W |
| 网页内播放 1080p 视频 | 4.5 W（不丢帧） | 未测 | 约 7.7 W |

Windows 刚开机的几分钟后台很忙，会读到 5–14 W，要等安静后再测。每一项都拍照核对过画面确实在动。

滚动那 5 W 来自三处修复：

- **每帧重画整屏。** 画面缓冲按面板尺寸分配，与系统选的显示档位不一致，窗口服务只好每帧整屏缩放。缓冲改成与 SkyLight 报告的档位同尺寸后，只重画变化的部分（`95360b1`、`8d30c3c`）。
- **更新画面时抬频。** 每次有新画面就提高 CPU、GPU 和内存频率，而滚动用不到。取消后滚动由 13.74 降到 10.29 W，帧率不变（`9f67aa3`）。跑分尚未复测。
- **静止后开始滚动只有 60 帧。** 静止时面板降到半速，节拍误用了这时的实测值（`adefd07`）。

**剩余差距在哪里。** 熄屏、关无线、不加载可选驱动、CPU 接近 0 时，整机仍有 5.0–5.2 W，折算到同样条件约比 Windows 高 2 W。这部分不在系统负载里。滚动时另有约 3 W 固定开销，与窗口大小关系不大（只差约 0.5 W）。

**静止逐项叠加。** 静止 6.36 W 为起点：保持 120 Hz 扫描 +0.68，GPU 不休眠 +0.03，GPU 固定 550 MHz +0.1，内存固定 1555 MHz +0.22，内存固定 2736 MHz +0.86 W。

**已经排除的方向。** 静止读数本身有约 ±0.3 W 波动，开机后几分钟还会持续回落，所以都用交替法测，不按先后顺序比。

| 猜想 | 实测 | 结论 |
|---|---|---|
| 内存频率没降下来 | 自动 6.58、6.17、6.15 W，固定 547 MHz 6.67、6.40、6.10 W | 排除 |
| 芯片内某一块在空转发热 | 50 个温度传感器都在 35–37 °C，彼此差不到 2 °C | 没有热点 |
| 引脚多开了板上供电 | 亮屏时逐个对照没有找到原因。放开 USB 信号中继（6、7）和音频编解码（191）的复位脚，交替三轮没有差别。**熄屏时再对照一次，才看到 Windows 会关掉引脚 54（面板供电）**，macOS 一直开着：关掉后 3.87→2.81 W | **熄屏差距的主因，已修**
| 停充设置造成损耗 | 压在 55% 与不限交替三轮，方向不一致 | 排除 |
| 固态盘和无线的 PCIe 链路没睡 | 两条都进 L1.2。关掉固态盘链路省电多耗约 1.2 W，两条都关约 1.8 W，与 Windows 关掉时的 1.4 W 相当 | 排除 |
| CPU 唤醒太频繁 | 本来约每秒 400 次，另加 200、1000 次测不出差别，加 4000 次约 +0.4 W | 不是大头 |
| CPU 整簇休眠不够 | 固件计量 CPU 只有约 0.1–0.2 W | 最多零点几瓦 |
| 收掉部分核心 | 静止和滚动都没有变化 | 排除 |
| 多开了供电 | 比对 799 个电源外设，多开 8 路稳压和 2 路参考时钟；全部撤掉 6.50 W，恢复 6.49 W | 空载，排除 |
| 内存没进低功耗状态 | macOS 静止时一直处于活动态，但 Windows 静止时也一样 | 不是两边的差距 |
| 画布或窗口尺寸 | 静止无影响，滚动约 0.5 W | 不是大头 |
| 总线和内存前端频率过高 | 两边用同一组测量口实测，Windows 内存前端静止和滚动都是 2133 MHz，macOS 静止 933、滚动 1612 MHz，各总线也是 Windows 更高 | 排除 |
| 系统缓存没有启用 | 激活后 14–20 MB 工作集的内存延迟减半，滚动却多耗 0.2–0.3 W | 可提速，不省电 |
| 画面缓冲没有压缩 | 滚动时开关压缩，9.46 对 9.52 W | 不省电 |
| 充电芯片的工作方式 | 第二条电源总线上的三片充电芯片逐字节对照，变换和输入设置相同 | 没有差别 |
| 多开的几路降压稳压器 | 安静采样后发现都是 CPU 簇的供电，CPU 一闲就自己关，采样程序本身也会把它叫醒 | 排除 |
| USB 物理层没有挂起 | 五路都放开挂起并确认进入 L2，熄屏 4.10/4.30 W，原样 4.37/4.03 W | 不省电 |
| 空口 USB 控制器的时钟 | 停掉 4.90/5.03/4.81 W，不停 4.97/4.92/4.76 W | 不省电 |
| 熄屏时没有通知 EC 进入待机 | 4.73 对 4.48 W（开机不久，波动大），与关无线叠加为 3.96 W | 单独看不省电 |
| 熄屏时内存频率更高 | Windows 熄屏一直在 2092 MHz 以上，macOS 是 547–768 MHz | 不是原因 |
| 固态盘没有进省电档 | 自动省电已启用（空 0.3 秒进 PS3，再空 5 秒进 PS4）。在线关掉它，让盘一直停在最高档 PS0，熄屏 4.40、4.05 W，打开时 4.14、4.44 W；强制 PS4 为 4.42、4.27 W | 排除。停在哪一档都不影响整机 |
| 固态盘和无线的 PCIe 配置不同 | 逐字节比对，L1.2 设置相同，只差中断、目标速率等无关位 | 不是原因 |
| 键盘背光 | 熄屏后相机确认没亮 | 不是原因 |
| 音频和计算协处理器没睡 | 共享内存里的睡眠计数：音频处理器 macOS 每秒醒约 113 次、78% 时间在睡，Windows 104 次、80%；计算处理器两边都一直睡 | 没有差别 |
| CPU 子系统没有整体下电 | 固件计数在 Windows 熄屏时同样是 0 | 没有差别 |
| CPU 唤醒比 Windows 多 | Windows 熄屏时每秒约 600–780 次空闲中断，比 macOS 还多；人为再加 400、1000 次，仍是 2.5–2.6 W | 排除 |
| 驱动每 3 秒写一次内核日志 | 这条路不经过系统统计，`iostat` 看不到。停掉后 4.11、4.50 W，停之前 4.21 W | 排除 |
| 固态盘一直有读写 | 每 0.1 秒随机读一次会多耗约 1.2–1.4 W，但空闲时 40 秒内多数时间没有读写 | 读写本身费电，不是静止差距的来源 |
| 无线和蓝牙芯片没有断电 | 不加载驱动，拉低两个使能脚 4.67、4.65 W，再断 3.3 V 为 4.67、4.60 W，原样 4.73、4.66 W | 排除 |
| 多开了 4 路 USB 参考时钟 | 关掉后 4.60 W，原样 4.76、4.61 W | 排除 |
| 内存总线流量大 | 熄屏时中位 66–71 MB/s | 流量很低，排除 |
| USB-C 信号中继一直通电 | 只把寄存器改成空闲没有用（约 0.02 W），断开供电才有用：交替三轮 2.90、2.72、2.86 W 降到 2.53、2.46、2.54 W | **约 0.32 W，已修** |
| 引脚 126（HDMI 检测）被固件设成输出 | 连同其余十几个引脚改成 Windows 的状态，交替三轮没有差别 | 排除 |
| 熄屏后显示电路还通着电 | 面板断电后，再把显示时钟、锁相环、供电域和总线票全部关掉，只再省约 0.1 W | 不值得单独做 |
| 板上哪里在发热 | 同一批测点熄屏对照：芯片温度相差 1–2 °C，九颗电源芯片和板上热敏电阻普遍高约 2.5 °C，没有哪一颗明显更热 | 热量不在主芯片，方向指向板上器件 |
| Windows 熄屏时内存进了低功耗状态 | 50 秒里全程活动态，2092 MHz 占 43 秒 | 两边一样 |
| 电源芯片引脚电平和稳压器模式 | 供电板 GPIO 输出电平一致，稳压器模式一致，差异只有随负载变化的电压 | 不是原因 |
| 两边的功率读数口径不同 | 同一 100 秒内 Windows 电能计数器为 2.74/2.53 W，macOS 用的固件功耗环为 2.75/2.51 W | 口径一致，差距是真的 |
| 无线 | 关掉 4.18/4.06 W，开着 4.62/4.03 W | 不是大头 |

**差距不在 CPU 和 GPU。** 12 月 23 日从电源芯片 PMK8550 的分路功率计读出 13 路供电，寄存器含义参考高通公开的 `qti_power_telemetry` 驱动，每格 1.5 毫瓦。开机 10 分钟后不连 SSH，测 60 秒：

| 状态 | macOS 整机 | 其中 13 路合计 | Windows 整机 | 其中 13 路合计 |
|---|---|---|---|---|
| 最低亮度静止 | 5.87 W | 0.38 W | 4.36–4.38 W | 0.66–0.76 W |
| 熄屏 | 4.90 W | 0.29 W | 2.17–2.24 W | 0.66–0.76 W |

13 路包括 CPU、GPU 和随内存频率变化的一路，macOS 都不比 Windows 高，Windows 的读数还含采样开销。熄屏时 2.7 W 的差距全在没有计量的供电上，所以继续调 CPU 频率对静止没有帮助。

**在 Windows 上反过来试。** 熄屏时逐项关掉它的省电功能，看哪项最值钱，测完已还原：

| 关掉的功能 | 整机变化 |
|---|---|
| PCIe 链路省电 | 2.72 → 4.11 W |
| USB 选择性挂起 | 2.59 → 3.53 W |
| 处理器深度空闲 | 没有变化 |

**机内 USB 集线器空闲挂起，省约 0.8 W。** USB-A 口和指纹接在同一颗集线器芯片上，它有 USB 2.0 和 USB 3 两条线，只要一条醒着就不省电。原来的驱动一直把它们拉着不让睡。现在口上没有设备满 10 秒，就先让系统停下端点，再把两条线一起挂起。熄屏交替三轮为 5.06→4.24、5.05→4.24、5.36→4.90 W。插入设备会自动醒来，睡眠唤醒后也能恢复（`32e1101`）。机内 USB-A 口还没有实际插拔过，插入是用外接集线器模拟的。

**同机 Linux 没有参考价值。** 用 Ubuntu 7.3 内核从内置盘启动，熄屏仍有 7.3–9.1 W，未用的时钟和供电一直没有被关闭，不能拿来对照。

**时钟和供电一次全关。** 静止时有 438 个时钟寄存器与 Windows 不同，集中在 GPU 域、5 个 USB 控制器、视频总线和两组 PCIe PHY。熄屏后照 Windows 的终态一次关掉显示链路、三路显示供电、视频接口、GPU 内存通路、闲置串口和 USB 控制器时钟，从 4.35–4.48 W 降到 3.96–4.07 W。再叠加关无线和 EC 待机，为 3.73 W。这些是一次性实验，关掉后要重启才能恢复，没有做成功能。

**空着的 USB-C 控制器会自动休息。** 原来的驱动写死“永远通电”。现在口上没有设备就先请系统把控制器降到最低电源状态，再停它的时钟（`2b15ec7`）。顺序不能反：背着系统停时钟时，任何程序查询 USB 端口属性都会让整机死机。省电测不出来，但消掉了每个空控制器约 2 秒一次的无谓中断。相机端口的休眠约省 0.1 W（`85e821e`）。

**Windows 熄屏后处于现代待机。** 它的系统日志在熄屏采样前记下了进入待机（事件 506），硬件低功耗停留时间为 0，说明整颗芯片并没有深睡，只是各个设备自己停了。这时会按 ACPI 表通知 EC，macOS 目前只在整机睡眠时发这个通知。

**只要画面在动，就有一笔与工作量无关的费用。** 40×40 的小方块由系统合成器移动，GPU 只忙 0.1–0.2%，整机却比静止多 1–1.5 W，10 帧和 120 帧几乎一样贵：

| 帧率 | 0 | 1 | 10 | 30 | 60 | 120 |
|---|---|---|---|---|---|---|
| 整机 | 5.9–6.6 W | 6.9 | 7.1 | 7.5 | 7.5 | 7.4–7.5 |

- **120 Hz 扫描约 0.6 W。** 花在从内存取画面，不挂图层或只填纯色时就省下来，与压缩、缩放无关。
- **内存频率被顶高，约 0.4 W。** 固件把各方投票的平均值相加、峰值取最大。我们把频率同时填进两栏，叠上 GPU 的票后，本该 1555 MHz 的内存跑在 2736 MHz。只填峰值后，小动画 7.81 降到 7.37 W，网页视频 8.25 降到 7.67 W。做法与 [Linux bcm-voter](https://github.com/torvalds/linux/blob/master/drivers/interconnect/qcom/bcm-voter.c) 对平均值和峰值的区分一致。

**低帧率画面改用 60 Hz 扫描。** 原来只有静止画面才降，现在画面以 60 帧或更低变化时也保持 60 Hz，出现快帧、鼠标移动或滚动时立刻回到 120 Hz。同场景交替测：

| 场景 | 固定 120 Hz | 按内容降速 |
|---|---|---|
| 30 帧动画 | 6.92 W | 6.45 W |
| 60 帧动画 | 7.29 W | 7.13 W |
| 逐字打字，两轮 | 7.04、7.04 W | 6.48、6.71 W |

24、25 帧的视频在 60 Hz 下节奏不匀，改用 48、50 Hz，每帧停留时间相同，25 帧视频 7.70 降到 7.37 W（`f26c3bf`）。其余节奏对不上的仍用 120 Hz。

**Windows 滚动时几乎不合成。** GPU 计数里只有浏览器自己约 15%，桌面合成器为 0，画面直接交给显示硬件叠加。macOS 每帧都由窗口服务重新合成。视频已能照此办理（见下节），滚动的窗口内容能否也直接送屏正在查。

**视频直接送屏。** 播放视频时，系统合成器每帧都让 GPU 把视频画进整张桌面。显示控制器其实有空闲的叠加管道，能自己缩放并把 YUV 转成 RGB。Core Animation 也支持把视频拆成单独的硬件图层，只是要求屏幕声明能接收该色域。我们在 Metal 驱动里按名称打开它的 `CA_DETACH_ANY_PRIMARIES`，内核用两条空闲管道接住这个图层：

| 1080p 25 帧硬解 | GPU 合成 | 直接送屏 |
|---|---|---|
| 整机 | 8.29 W | 7.57 W |
| GPU 休眠时间 | 0–14% | 64–77% |

- 支持 8 位和 10 位 4:2:0，1080p、4K 的 H.264、HEVC、AV1 均已显示正确。
- 视频上方有滚动弹幕时，桌面图层仍要每帧重画，省得较少。紧贴 Safari 工具栏的视频也一样，工具栏的透明效果会每帧取样。
- 由 `debug.x1e_video_layer` 控制，默认打开，短睡后颜色不变，画中画待重验。

**无线是目前最大的单项。** 关无线与开无线相比，Windows 只差约 0.1–0.25 W，macOS 差约 0.56 W。打开省电能省 0.4–0.5 W，现已默认打开：

- 省下的电全部来自网卡整片掉电。只禁止整片掉电，就一点都不省。
- 网卡原来每 5 个信标才醒一次，单播要等约 300 毫秒。按上游时机设置 DTIM 策略后降到 67–100 毫秒（`9c06520`）。
- 漏广播的原因在主机侧，不在固件。省电时广播帧的对端编号常为 0，上游 ath12k 只按编号查对端，查不到就当成未加密帧丢弃。按发送方地址补查后全部收到（`a563cb3`）。这一处值得报给上游。
- 同机 Windows 省电时单播延迟 6–160 毫秒，说明网卡同样在打盹，200 个广播收到 199 个。

**四个系统服务反复拉起。** `mobileactivationd`、`ospredictiond`、`xprotectd`、`prngseedd` 在本机起不来，launchd 每 10 秒重试一次。前两个改用上游的替身 `x1e-absentd`，后两个停用，日志里不再出现重试。静止功耗没有可测变化。

**参考来源。** 降压器电压用 RPMh 的 VoltSet 命令，寄存器和投票关系见 [Linux qcom-rpmh-regulator](https://github.com/torvalds/linux/blob/master/drivers/regulator/qcom-rpmh-regulator.c)。整机深睡需要唤醒控制器接管 GPIO，见 Linux 提交 `ad01c2b2f291` 和 `95f827ceb21e`。

**谁在拦着不让睡。** 常开处理器可以每秒记录各子系统的低功耗投票，结果写在 `0x0c320000`。本机子系统的名单见[高通内核 sys_pm_vx.c](https://github.com/OnePlusOSS/android_kernel_oneplus_sm8845/blob/HEAD/drivers/soc/qcom/sys_pm_vx.c) 的 `drv_names_x1e80100`。亮屏静止时，每次采样都在拦的只有内存控制器附属电源，音频处理器偶尔拦。这个办法留给整机深睡时用。

**原厂驱动从哪里取。** 宏碁支持页按型号 `SFA14-11` 能查到本机专用驱动包，不需要序列号，最新一套是 2025 年 12 月 5 日的 All Driver package 2.0。国际站和中国站都没有给这个型号提供 BIOS。相近型号 SF14-11 的 BIOS 1.27 固件标识、系列名和主板都不符，不能刷到本机。

## 如何补充新发现

遇到新问题，先从现象找相似实现，再核对芯片、外设、系统版本和测试条件。找到有用的改动就补上仓库、具体提交或报告、它改善了什么、宏碁如何验证。失败的对照也值得保留。专题变长再单独拆页，实机结果回写[宏碁实测](acer-sfa14-11.md)，产品范围以[里程碑](../../MILESTONES.md)为准。
