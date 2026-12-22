# 本期目标：宏碁 SFA14-11 日常功耗与三项体验修复

按 nwjq/Snapdragon-Hackintosh 的 acer/sfa14-11 分支 AGENTS.md、CLAUDE.md 和 MILESTONES.md，自主开发、修复并实机验证宏碁 SFA14-11。沿用原编号和已通过的结果。

## 主线：日常功耗，最重要

现状（12 月 22 日，m242）：桌面静止约 6.2 W，条件是最低亮度、无线连着、插电停充。本期开始时为 10.5 W，当时亮度较高，两者不能直接相减。轻负载还没有按新口径测。

目标（12 月 22 日用户收紧，原为 5 W 和 7 W）：静止 3 W 以内，看网页、打字、滚动等轻负载平均 5 W 以内，风扇不转。不得只因难做而放宽。

标定：同芯片机器在 Windows 下的轻度使用。下面前四行出自 Tom's Hardware 的同一套测试（150 尼特，网页、视频流、OpenGL 混合），功耗按电池容量除以续航折算，假设电量全部用完。

| 机器 | 系统 | 电池 / 续航 | 平均功耗 |
|---|---|---|---|
| [Surface Laptop 13.8](https://www.tomshardware.com/laptops/snapdragon-x-elite-laptops-last-15-hours-on-our-battery-test-but-intel-systems-not-that-far-behind) | Windows | 54 Wh / 15:37 | 3.5 W |
| [HP OmniBook X，X1E-78-100](https://www.tomshardware.com/laptops/ultrabooks-ultraportables/hp-omnibook-x-review) | Windows | 59 Wh / 16:18 | 3.6 W |
| [宏碁 Swift 14 AI，X1E-78-100](https://www.tomshardware.com/uk/laptops/ultrabooks-ultraportables/acer-swift-14-ai-review) | Windows | 75 Wh / 17:32 | 4.3 W |
| [MacBook Pro 14 M3](https://www.tomshardware.com/laptops/snapdragon-x-elite-laptops-last-15-hours-on-our-battery-test-but-intel-systems-not-that-far-behind) | macOS | 70 Wh / 17:16 | 4.1 W |
| [Swift Go 14 AI，X Plus](https://www.notebookcheck.net/Acer-Swift-Go-14-AI-laptop-review-24-hour-runtime-for-the-MacBook-Air-competitor-with-Snapdragon.928808.0.html) | Windows | 静止最低 / 平均，实测 | 3.7 / 6.5 W |
| [Surface Laptop 7](https://github.com/qBitnaut/omarchy-dragon-sl7) | Linux | 静止，作者自报 | 2.9 W |
| 本机，Ubuntu 26.04 / 7.3，未调优 | Linux | 文字控制台静止，同一张固件功耗表 | 9.0–10.1 W |

没有找到 SFA14-11 本身的公开续航。Windows 能做到的，macOS 按同样的水平要求。

验收：
- 轻负载用同一口径，亮度约 150 尼特，网页滚动、打字、视频流混合至少 30 分钟，平均不超过 5 W。
- 静止用最低亮度、无线连着、停充，至少 60 个样本，中位数不超过 3 W。

1. 先研究再动手。通读骁龙平板（一加、小米）、联想上游、同芯片 Linux 的源码和报告，弄清它们怎么做 CPU 空闲与调度、GPU 调频与休眠、内存和总线降频、供电、屏幕刷新、外设休眠。逐项对照宏碁，列出缺了什么、预计影响多大，附来源。
2. 做功耗账本。静止和轻负载分别拆到 CPU、GPU、内存总线、屏幕、无线、存储、USB、音频等，找出持续占用 CPU 的后台任务和频繁唤醒的来源，包括我们自己装的服务、驱动轮询和控制台。
3. 从占比最大的开始修，每项交替对照，记录改前改后的瓦数。已有线索待验证：处理器平时只进浅休眠；内存动态调频没有运行；系统玻璃弹窗开着时 GPU 占用 96%、整机约 30 W。

## 另外三项

- 画面不闪（F06）：根治桌面横向暗带。GPU 休眠照常开启，连拍 10 分钟无暗带。
- 4K 120 帧视频（E03、F09）：同一视频 AV1 流畅、HEVC 卡顿。两种编码均走硬解，连播 10 分钟不卡、音画同步，全屏和画中画正常。
- 低功耗睡眠（I06）：芯片真正进入深睡，短睡掉电明显下降，再交给用户做整夜验收。

## 随重启顺带做

- 键盘背光重启后恢复（B04）。
- 开机标志和输密码时的闪烁（A01、A02）。
- B 站唤醒后报“网络状况异常”。
- 控制台降低后台占用并验证登录自启。
- 重测跑分。
- 评估上游新合并。

## 规则

- 遇到难题先看别人的源码和思路，再自己设计。遵守洁净室和许可要求，参考来源写进文档。
- 目标期间可随时重启宏碁，只用管理员账户 arc 测试。固件可改，但先整片备份并确认能写回；没有恢复手段、可能变砖的先问。
- 功耗改动不能牺牲流畅度，每次复测滚动和唤醒。专门的 GPU 性能优化仍暂停，为省电所需的除外。
- 不拿锁屏、降亮度或关功能充当省电成果。没测过的不写成结论。
- 自主排查实测，用户不是测试工具。只在有实质结果时用一两句话简报。
- 保护控制端 Mac 和其他盘。凭据、机器标识、私有日志、专有文件不入库。一次提交只做一件事，中文说明，推送 nwjq，不强推。
- 指纹、重装恢复、外接屏和充电口切换放到下一期。

## 完成条件

以上主线和三项均达标并有实机证据，顺带项都有结论，里程碑和实测文档已更新并推送，整夜睡眠已交给用户验收。

某项确实达不到时，须有完整的功耗账本、已试方案和外部对照，说明卡在哪里。
