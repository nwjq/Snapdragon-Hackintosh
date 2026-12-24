// SPDX-License-Identifier: MIT
import AppKit
import ServiceManagement
import SwiftUI

func formatted(_ v: Double, _ digits: Int = 1) -> String {
    guard v.isFinite && v >= 0 else { return "—" }
    return String(format: "%.*f", digits, v)
}
func pct(_ v: Double, _ digits: Int = 0) -> String {
    v < 0 ? "—" : formatted(v, digits) + "%"
}
func videoRate(_ rate: Double) -> String {
    rate < 0 ? "—" : formatted(rate, rate > 0 && rate < 1 ? 1 : 0) + " 帧/秒"
}
func coolingName(_ id: Int32) -> String? {
    switch id {
    case 1: "节能"
    case 2, 3: "均衡"
    case 4, 5: "性能"
    case 6, 7: "高性能"
    default: nil
    }
}
func bytes(_ v: UInt64) -> String {
    if v == UInt64.max { return "—" }
    if v == 0 { return "0 MB" }
    if v < 1 << 20 { return "<1 MB" }
    if v < 1 << 30 { return "\(v >> 20) MB" }
    return formatted(Double(v) / 1073741824) + " GB"
}
func duration(_ minutes: Int32) -> String? {
    guard minutes > 0 && minutes < 6000 else { return nil }
    return minutes < 60 ? "\(minutes) 分钟" : "\(minutes / 60) 小时 \(minutes % 60) 分"
}

extension AcerReading {
    var onBattery: Bool { connected == 0 }
    /// Battery terminal power, positive while it supplies the machine.
    /// No sensor reports whole-machine power while the adapter is in.
    var systemWatts: Double {
        guard onBattery, millivolts > 0, milliamps < 0 else { return -1 }
        return Double(millivolts) * Double(-milliamps) / 1e6
    }
    var chargeWatts: Double {
        guard !onBattery, millivolts > 0, milliamps > 0 else { return -1 }
        return Double(millivolts) * Double(milliamps) / 1e6
    }
}

struct PointInTime {
    let date: Double
    let work: Double
    let watts: Double
    let mode: Int32
}

enum BarLabel: String, CaseIterable {
    case power, heat, load, icon
    var title: String {
        switch self {
        case .power: "电量和功耗"
        case .heat: "温度和风扇"
        case .load: "CPU 占用"
        case .icon: "仅图标"
        }
    }
}

enum Curve: String { case watts, work }

private final class Meter {
    private var state = AcerSampler()
    private let queue = DispatchQueue(label: "org.x1e.monitor.read", qos: .utility)
    func read(fan: Bool, _ reply: @escaping (AcerReading) -> Void) {
        queue.async {
            let result = acerRead(&self.state, fan ? 1 : 0)
            DispatchQueue.main.async { reply(result) }
        }
    }
}

@MainActor
final class Monitor: ObservableObject {
    static let history = 1800.0

    /// Only a panel that can be seen is laid out again for a new reading. The menu bar item reads it by itself.
    var reading: AcerReading { willSet { if visible { objectWillChange.send() } } }
    @Published var period = 60
    @Published var message = ""
    @Published var pinned: Bool { didSet { store.set(pinned, forKey: "pinned"); pinChanged?() } }
    @Published var label: BarLabel { didSet { store.set(label.rawValue, forKey: "label"); update() } }
    @Published var curve: Curve?
    @Published var recording: Date?
    @Published var openAtLogin = SMAppService.mainApp.status == .enabled
    @Published var showMore: Bool { didSet { store.set(showMore, forKey: "more") } }

    var pinChanged: (() -> Void)?
    var onRead: (() -> Void)?
    var close: (() -> Void)?

    private(set) var samples = [PointInTime]()
    private var rows = [String]()
    private var timer: Timer?
    private var visible = false
    private var screenOff = false
    private var readingNow = false
    private let meter = Meter()
    private let store = UserDefaults.standard

    init(preview: AcerReading? = nil, samples: [PointInTime] = []) {
        var blank = AcerReading()
        blank.mode = -1
        blank.connected = -1
        blank.swapped = UInt64.max
        reading = preview ?? blank
        self.samples = samples
        pinned = store.bool(forKey: "pinned")
        showMore = store.bool(forKey: "more")
        label = BarLabel(rawValue: store.string(forKey: "label") ?? "") ?? .power
        for (name, off) in [(NSWorkspace.screensDidSleepNotification, true), (NSWorkspace.screensDidWakeNotification, false)] {
            NSWorkspace.shared.notificationCenter.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.screen(off: off) }
            }
        }
    }

    /// Whole-machine power on battery, CPU activity on the adapter, unless picked by hand.
    var shownCurve: Curve { curve ?? (reading.onBattery ? .watts : .work) }

    var recent: [PointInTime] {
        let cutoff = reading.time - Double(period)
        return samples.filter { $0.date >= cutoff }
    }

    func update() {
        guard !readingNow else { return }
        readingNow = true
        // Reading the fan talks to the embedded controller, so skip it when nobody looks.
        meter.read(fan: visible || label == .heat || recording != nil) { [weak self] item in
            guard let self else { return }
            self.readingNow = false
            if item.work >= 0 {
                self.samples.removeAll { $0.date < item.time - Self.history }
                self.samples.append(PointInTime(date: item.time, work: item.work, watts: item.systemWatts, mode: item.mode))
            }
            self.reading = item
            if self.recording != nil { self.rows.append(Self.row(item)) }
            self.onRead?()
        }
    }

    /// Once a second with the panel open or while recording, every five seconds for the menu bar, not at all with the screen off.
    func run(visible: Bool) {
        if visible { objectWillChange.send() }
        self.visible = visible
        schedule()
        update()
    }
    private func screen(off: Bool) {
        screenOff = off
        schedule()
        guard !off else { return }
        update()
        // Loads are the difference between two readings.
        DispatchQueue.main.asyncAfter(deadline: .now() + 1) { [weak self] in self?.update() }
    }
    private func schedule() {
        let step = recording != nil ? 1.0 : screenOff ? 0 : visible ? 1.0 : 5.0
        guard timer?.timeInterval ?? 0 != step else { return }
        timer?.invalidate()
        timer = nil
        guard step > 0 else { return }
        let next = Timer(timeInterval: step, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.update() }
        }
        next.tolerance = step * 0.12
        RunLoop.main.add(next, forMode: .common)
        timer = next
    }

    func choose(_ mode: Int32) {
        let status = acerSelectMode(mode)
        if status == 0 {
            reading.mode = mode
            update()
        } else {
            say("切换失败（\(status)），请检查当前驱动")
        }
    }

    func batterySettings() {
        if let url = URL(string: "x-apple.systempreferences:com.apple.Battery-Settings.extension") {
            NSWorkspace.shared.open(url)
        }
    }

    func toggleLogin() {
        do {
            if openAtLogin { try SMAppService.mainApp.unregister() } else { try SMAppService.mainApp.register() }
        } catch {
            say("登录启动设置失败：\(error.localizedDescription)")
        }
        openAtLogin = SMAppService.mainApp.status == .enabled
    }

    func say(_ text: String) {
        message = text
        DispatchQueue.main.asyncAfter(deadline: .now() + 2.5) { [weak self] in
            if self?.message == text { self?.message = "" }
        }
    }

    // MARK: Recording

    private static let columns = "时间,整机功耗W,充电功率W,CPU活动量%,CPU占用%,C0_GHz,C0%,C0°C,C1_GHz,C1%,C1°C,C2_GHz,C2%,C2°C,"
        + "GPU_MHz,GPU%,GPU°C,SoC°C,风扇RPM,硬解帧每秒,硬编帧每秒,电量%,内存MB,调度,散热档"
    private static let stamp: DateFormatter = {
        let f = DateFormatter()
        f.locale = Locale(identifier: "en_US_POSIX")
        f.dateFormat = "yyyy-MM-dd HH:mm:ss"
        return f
    }()
    /// An unavailable value stays empty instead of looking like a measured zero.
    private static func row(_ m: AcerReading) -> String {
        func n(_ v: Double, _ digits: Int = 1) -> String { v < 0 ? "" : String(format: "%.*f", digits, v) }
        var cells = [stamp.string(from: .now), n(m.systemWatts, 2), n(m.chargeWatts, 2), n(m.work), n(m.cpu)]
        for c in [m.c0, m.c1, m.c2] { cells += [n(c.ghz, 3), n(c.percent), n(c.degrees)] }
        cells += [n(Double(m.megahertz), 0), n(m.gpu), n(m.gpuTemp), n(m.soc), n(Double(m.fan), 0),
                  n(m.decodeRate), n(m.encodeRate), n(Double(m.battery), 0),
                  m.ram > 0 ? "\(m.inUse >> 20)" : "", m.mode == 2 ? "省电" : m.mode == 1 ? "正常" : "",
                  coolingName(m.cooling) ?? ""]
        return cells.joined(separator: ",")
    }

    func toggleRecording() {
        guard recording != nil else {
            rows = [Self.columns]
            recording = .now
            schedule()
            return
        }
        recording = nil
        schedule()
        let text = "\u{feff}" + rows.joined(separator: "\n") + "\n"
        rows = []
        let panel = NSSavePanel()
        panel.nameFieldStringValue = "宏碁功耗 " + Self.stamp.string(from: .now).replacingOccurrences(of: ":", with: "-") + ".csv"
        NSApp.activate(ignoringOtherApps: true)
        guard panel.runModal() == .OK, let url = panel.url else { return }
        do { try text.write(to: url, atomically: true, encoding: .utf8); say("已保存") }
        catch { say("保存失败：\(error.localizedDescription)") }
    }

    func copyStats() {
        let m = reading
        let lines = [
            "SFA14-11 · " + Self.stamp.string(from: .now),
            "调度 " + (m.mode == 2 ? "省电" : m.mode == 1 ? "正常" : "其他"),
            m.systemWatts >= 0 ? "整机 \(formatted(m.systemWatts)) W（电池输出）" : "整机功耗 接电源时读不到",
            "CPU 占用 \(pct(m.cpu, 1))，频率加权活动量 \(pct(m.work, 1))",
            [m.c0, m.c1, m.c2].enumerated().map { i, c in
                "C\(i) \(formatted(c.ghz, 2)) GHz \(pct(c.percent, 1)) \(formatted(c.degrees)) °C"
            }.joined(separator: " · "),
            "GPU \(formatted(Double(m.megahertz), 0)) MHz \(pct(m.gpu, 1)) \(formatted(m.gpuTemp)) °C",
            m.videoFault != 0 ? "VPU 异常" : "VPU 硬解 \(videoRate(m.decodeRate))，硬编 \(videoRate(m.encodeRate))",
            "SoC \(formatted(m.soc)) °C，风扇 \(formatted(Double(m.fan), 0)) RPM",
            coolingName(m.cooling).map { "散热策略 \($0)（EC \(m.cooling)）" } ?? "散热策略未读到",
            "内存 \(bytes(m.inUse)) / \(bytes(m.ram))，已压缩 \(bytes(m.compressed))，已交换 \(bytes(m.swapped))",
            "电量 \(pct(Double(m.battery)))，\(m.millivolts) mV，\(m.milliamps) mA，\(formatted(m.cellTemp)) °C，"
                + "健康 \(pct(Double(m.health)))，循环 \(m.cycles) 次，停充阈值 \(pct(Double(m.charge)))"
        ]
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(lines.joined(separator: "\n"), forType: .string)
        say("已复制当前读数")
    }
}
