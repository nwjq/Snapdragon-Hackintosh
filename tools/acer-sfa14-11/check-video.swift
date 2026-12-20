// SPDX-License-Identifier: MIT
// swiftc -O -swift-version 6 check-video.swift -o /tmp/check-video
// Constant-rate clips starting at PTS zero. Only use --preroll when
// the decoder trace confirms one extra DoNotOutput submission.
import AVFoundation
import Cocoa
import QuartzCore
import VideoToolbox

func fail(_ message: String) -> Never {
    FileHandle.standardError.write(Data((message + "\n").utf8))
    exit(1)
}

func decodedFrames() -> Int {
    var storage = [UInt8](repeating: 0, count: 1024)
    var length = storage.count
    guard sysctlbyname("debug.x1e_vpu_status", &storage, &length, nil, 0) == 0 else {
        fail("无法读取宏碁 VPU 状态")
    }
    let status = String(decoding: storage.prefix { $0 != 0 }, as: UTF8.self).split(separator: " ")
    guard status.contains("st=20"), status.contains("err=0"), status.contains("sysErr=0"),
          let field = status.first(where: { $0.hasPrefix("dec=") }),
          let value = Int(field.dropFirst(4)) else {
        fail("VPU 尚未就绪或状态异常")
    }
    return value
}

@MainActor
final class Playback: NSObject {
    let window = NSWindow(contentRect: NSMakeRect(0, 0, 1024, 576), styleMask: [.titled],
                          backing: .buffered, defer: false)
    let output = AVPlayerItemVideoOutput(pixelBufferAttributes: CVPixelBufferAttributes())
    let layer = AVPlayerLayer()
    let player = AVPlayer()
    let item: AVPlayerItem
    let count: Int
    let hd = CommandLine.arguments.dropFirst(3).contains("--1080p25")
    let preroll = CommandLine.arguments.dropFirst(3).contains("--preroll")
    var rate: Int32 { hd ? 25 : 30 }
    let before = decodedFrames()
    var last = -1
    var ended = false
    var offsets = [Double]()
    var deadline = 0.0

    init(path: String, frames: Int) {
        count = frames
        item = AVPlayerItem(url: URL(fileURLWithPath: path))
        super.init()
        item.forwardPlaybackEndTime = CMTime(value: Int64(count), timescale: rate)
        item.add(output)
        player.isMuted = true
        player.replaceCurrentItem(with: item)
        layer.player = player
        window.contentView?.wantsLayer = true
        window.contentView?.layer = layer
        window.title = hd ? "宏碁 1080p 硬解检查" : "宏碁 4K 硬解检查"
        window.center()
        window.makeKeyAndOrderFront(nil)
        NotificationCenter.default.addObserver(self, selector: #selector(finish),
            name: AVPlayerItem.didPlayToEndTimeNotification, object: item)
        deadline = CACurrentMediaTime() + Double(count) / Double(rate) + 15
        Timer.scheduledTimer(timeInterval: 0.006, target: self, selector: #selector(poll),
                             userInfo: nil, repeats: true)
        player.play()
    }

    @objc func finish() { ended = true }

    @objc func poll() {
        let now = CACurrentMediaTime()
        if item.status == .failed { fail(item.error?.localizedDescription ?? "播放失败") }
        if now > deadline { fail("播放超时，已取 \(offsets.count) 帧") }
        let time = output.itemTime(forHostTime: now)
        if time.isNumeric, output.hasNewPixelBuffer(forItemTime: time) {
            let (frame, pts) = output.pixelBufferAndDisplayTime(forItemTime: time)
            guard let buffer = frame, pts.isNumeric else { fail("无法读取视频帧或时间戳") }
            guard buffer.size.width == (hd ? 1920 : 3840), buffer.size.height == (hd ? 1080 : 2160) else {
                fail(hd ? "样片必须是 1920×1080" : "样片必须是 3840×2160")
            }
            let index = Int((pts.seconds * Double(rate)).rounded())
            if index > last {
                offsets.append(abs(pts.seconds - item.currentTime().seconds) * 1000)
                last = index
            }
        }
        guard ended else { return }
        let delta = decodedFrames() - before
        let p99 = offsets.isEmpty ? "-" : String(format: "%.2f", offsets.sorted()[offsets.count * 99 / 100])
        print("取帧 \(offsets.count)/\(count)，末帧 \(last)，硬解增量 \(delta)，时钟偏差 P99 \(p99) ms")
        // The clock also advances on an empty video layer. Conversely, a
        // software decoder can supply every frame while VPU is unresponsive.
        guard layer.isReadyForDisplay, offsets.count == count, last == count - 1 else {
            fail("画面未就绪、缺帧或时间戳不连续")
        }
        guard delta - count == (preroll ? 1 : 0) else { fail("硬解计数不符，请关掉其他视频并查看解码服务日志") }
        exit(0)
    }
}

let flags = CommandLine.arguments.dropFirst(3)
guard CommandLine.arguments.count >= 3, Set(flags).count == flags.count,
      Set(flags).isSubset(of: ["--1080p25", "--preroll", "--register-vp9"]), let count = Int(CommandLine.arguments[2]),
      count > 0 else {
    fail("用法 check-video <视频文件> <从片头播放的帧数> [--1080p25] [--preroll] [--register-vp9]")
}
// vt_dec_e2e registers VP9 before opening the asset. Keep the default
// AVPlayer path separate so it can be tested in a fresh process.
if flags.contains("--register-vp9") {
    VTRegisterSupplementalVideoDecoderIfAvailable(kCMVideoCodecType_VP9)
    print("已请求注册 VP9 补充解码器")
}
let app = NSApplication.shared
app.setActivationPolicy(.regular)
let check = Playback(path: CommandLine.arguments[1], frames: count)
app.activate(ignoringOtherApps: true)
withExtendedLifetime(check) { app.run() }
