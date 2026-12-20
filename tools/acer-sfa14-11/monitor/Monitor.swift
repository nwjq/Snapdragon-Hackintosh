// SPDX-License-Identifier: MIT
import AppKit
import SwiftUI

let cyan = Color(red: 0.29, green: 0.77, blue: 1)
let mint = Color(red: 0.37, green: 0.87, blue: 0.70)
let amber = Color(red: 1, green: 0.76, blue: 0.42)
let muted = Color(white: 0.69)
let faint = Color(white: 0.54)
let base = Color(red: 0.080, green: 0.088, blue: 0.103)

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

struct PointInTime {
    let date: Double
    let value: Double
    let mode: Int32
}

private final class Meter {
    private var state = AcerSampler()
    private let queue = DispatchQueue(label: "org.x1e.monitor.read", qos: .utility)
    func initial() -> AcerReading { queue.sync { acerRead(&state) } }
    func read(_ reply: @escaping (AcerReading) -> Void) {
        queue.async {
            let result = acerRead(&self.state)
            DispatchQueue.main.async { reply(result) }
        }
    }
}

@MainActor
final class Monitor: ObservableObject {
    @Published var reading: AcerReading
    @Published var pinned = false
    @Published var period = 60
    @Published var message = ""
    private(set) var samples = [PointInTime]()
    private var timer: Timer?
    private var readingNow = false
    private let meter = Meter()
    weak var window: NSWindow?

    init() { reading = meter.initial() }

    var accent: Color { reading.mode == 2 ? mint : cyan }
    var recent: [PointInTime] {
        let cutoff = reading.time - Double(period)
        return samples.filter { $0.date >= cutoff }
    }

    func update() {
        guard !readingNow else { return }
        readingNow = true
        meter.read { [weak self] item in
            guard let self else { return }
            self.readingNow = false
            if item.work >= 0 {
                self.samples.removeAll { $0.date < item.time - 300 }
                if let last = self.samples.last, item.time - last.date < 0.5 {
                    self.samples.removeLast()
                }
                self.samples.append(PointInTime(date: item.time, value: item.work, mode: item.mode))
            }
            self.reading = item
        }
    }

    func run(_ visible: Bool) {
        guard visible != (timer != nil) else { return }
        timer?.invalidate()
        timer = nil
        if visible {
            if !samples.isEmpty { update() }
            timer = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [weak self] _ in
                MainActor.assumeIsolated { self?.update() }
            }
            timer?.tolerance = 0.12
        }
    }

    func pin() {
        pinned.toggle()
        window?.level = pinned ? .floating : .normal
    }
    func choose(_ mode: Int32) {
        let status = acerSelectMode(mode)
        if status == 0 {
            reading.mode = mode
            message = ""
            update()
        } else {
            message = "切换失败（\(status)），请检查当前驱动"
        }
    }

    func batterySettings() {
        if let url = URL(string: "x-apple.systempreferences:com.apple.Battery-Settings.extension") {
            NSWorkspace.shared.open(url)
        }
    }

    func copyStats() {
        let m = reading
        let lines = [
            "SFA14-11 · " + Date.now.formatted(),
            "调度 " + (m.mode == 2 ? "省电" : m.mode == 1 ? "正常" : "其他"),
            "CPU 占用 \(pct(m.cpu, 1))，频率加权活动量 \(pct(m.work, 1))",
            [m.c0, m.c1, m.c2].enumerated().map { i, c in
                "C\(i) \(formatted(c.ghz, 2)) GHz \(pct(c.percent, 1)) \(formatted(c.degrees)) °C"
            }.joined(separator: " · "),
            "GPU \(formatted(Double(m.megahertz), 0)) MHz \(pct(m.gpu, 1)) \(formatted(m.gpuTemp)) °C",
            m.videoFault != 0 ? "VPU 异常" : "VPU 硬解 \(videoRate(m.decodeRate))，硬编 \(videoRate(m.encodeRate))",
            "SoC \(formatted(m.soc)) °C，风扇 \(formatted(Double(m.fan), 0)) RPM",
            coolingName(m.cooling).map { "散热策略 \($0)（EC \(m.cooling)）" } ?? "散热策略未读到",
            "内存 \(bytes(m.inUse)) / \(bytes(m.ram))，已压缩 \(bytes(m.compressed))，已交换 \(bytes(m.swapped))",
            "电量 \(pct(Double(m.battery)))，当前停充阈值 \(pct(Double(m.charge)))"
        ]
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(lines.joined(separator: "\n"), forType: .string)
        message = "已复制当前读数"
        DispatchQueue.main.asyncAfter(deadline: .now() + 2) { [weak self] in
            if self?.message == "已复制当前读数" { self?.message = "" }
        }
    }
}

struct Trend: View {
    let items: [PointInTime]
    let time: Double
    let period: Int
    let accent: Color
    var body: some View {
        let peak = items.map(\.value).max() ?? 0
        let top = [2.0, 4, 10, 20, 40, 60, 80, 100].first { $0 >= peak * 1.05 } ?? 100
        Canvas { ctx, size in
            let width = size.width - 39, height = size.height - 14
            for step in 0...4 {
                let y = 7 + height * CGFloat(step) / 4
                var line = Path()
                line.move(to: .init(x: 0, y: y))
                line.addLine(to: .init(x: width, y: y))
                ctx.stroke(line, with: .color(.white.opacity(step == 4 ? 0.14 : 0.08)),
                           style: StrokeStyle(lineWidth: 0.8, dash: step == 4 ? [] : [3, 4]))
                if step % 2 == 0 {
                    let label = Text(pct(top * Double(4 - step) / 4)).font(.system(size: 10)).foregroundColor(faint)
                    ctx.draw(label, at: .init(x: size.width, y: y), anchor: .trailing)
                }
            }
            var points = [CGPoint]()
            func drawRun() {
                guard let first = points.first, let last = points.last else { return }
                var line = Path()
                line.addLines(points)
                var area = line
                area.addLine(to: .init(x: last.x, y: height + 7))
                area.addLine(to: .init(x: first.x, y: height + 7))
                area.closeSubpath()
                ctx.fill(area, with: .linearGradient(Gradient(colors: [accent.opacity(0.33), accent.opacity(0.035)]),
                         startPoint: .zero, endPoint: .init(x: 0, y: height + 7)))
                ctx.stroke(line, with: .color(accent),
                           style: StrokeStyle(lineWidth: 1.9, lineCap: .round, lineJoin: .round))
            }
            var prior: PointInTime?
            for item in items {
                let x = width * (1 - (time - item.date) / Double(period))
                let y = 7 + height * (1 - item.value / top)
                if let prev = prior {
                    if item.date - prev.date > 3 { drawRun(); points.removeAll() }
                    if item.mode != prev.mode {
                        var mark = Path()
                        mark.move(to: .init(x: x, y: 7))
                        mark.addLine(to: .init(x: x, y: height + 7))
                        ctx.stroke(mark, with: .color(.white.opacity(0.35)),
                                   style: StrokeStyle(lineWidth: 1, dash: [2, 3]))
                    }
                }
                prior = item
                points.append(.init(x: x, y: y))
            }
            drawRun()
            if let p = points.last, let prior, time - prior.date < 2.5 {
                ctx.fill(Path(ellipseIn: CGRect(x: p.x - 6, y: p.y - 6, width: 12, height: 12)), with: .color(accent.opacity(0.2)))
                ctx.fill(Path(ellipseIn: CGRect(x: p.x - 3, y: p.y - 3, width: 6, height: 6)), with: .color(accent))
            }
        }
        .accessibilityLabel("CPU 活动量趋势，过去 \(period) 秒")
    }
}

private struct Pane: ViewModifier {
    var padding: CGFloat
    func body(content: Content) -> some View {
        content.padding(padding)
            .background(.white.opacity(0.049), in: RoundedRectangle(cornerRadius: 16))
            .overlay(RoundedRectangle(cornerRadius: 16).stroke(.white.opacity(0.074), lineWidth: 0.8))
    }
}

struct Panel: View {
    @ObservedObject var model: Monitor
    let small: Bool
    var accent: Color { model.accent }
    var gap: CGFloat { small ? 7 : 11 }
    var inset: CGFloat { small ? 10 : 14 }
    let card = Color.white.opacity(0.049)
    let label = Font.system(size: 12, weight: .medium)
    let detail = Font.system(size: 11, weight: .medium)
    let headline = Font.system(size: 14, weight: .semibold)

    func glyph(_ name: String, _ hue: Color, _ size: CGFloat = 14) -> some View {
        Image(systemName: name).font(.system(size: size, weight: .medium))
            .foregroundStyle(hue)
    }

    func chip(_ symbol: String, _ text: String, _ color: Color) -> some View {
        HStack(spacing: 4) {
            glyph(symbol, color, 10)
            Text(text).font(detail).foregroundStyle(color)
        }.padding(.vertical, 4).padding(.horizontal, 8)
            .background(color.opacity(0.095), in: Capsule())
    }

    var heading: some View {
        HStack(spacing: 11) {
            glyph("cpu", accent, 20)
                .frame(width: 37, height: 37)
                .background(accent.opacity(0.12), in: RoundedRectangle(cornerRadius: 11))
            VStack(alignment: .leading, spacing: 2) {
                Text("骁龙 X Elite").font(.system(size: 17, weight: .semibold))
                Text(model.reading.mode < 0 ? "当前系统未提供宏碁调度接口" : "X1E-78-100   ·   12 核   ·   SFA14-11")
                    .font(detail).foregroundStyle(model.reading.mode < 0 ? amber : muted)
            }
            Spacer()
            Button(action: model.pin) {
                glyph(model.pinned ? "pin.fill" : "pin", model.pinned ? accent : muted)
                    .frame(width: 32, height: 32)
                    .background(model.pinned ? accent.opacity(0.14) : card, in: RoundedRectangle(cornerRadius: 10))
            }
            .help(model.pinned ? "取消置顶" : "窗口置顶")
            .accessibilityLabel(model.pinned ? "取消置顶" : "窗口置顶")
            Button(action: model.copyStats) {
                glyph("doc.on.doc", muted)
                    .frame(width: 32, height: 32).background(card, in: RoundedRectangle(cornerRadius: 10))
            }
            .accessibilityLabel("复制读数").help("复制当前读数")
        }
    }

    func modeButton(_ mode: Int32, _ title: String, _ icon: String, _ color: Color) -> some View {
        let selected = model.reading.mode == mode
        return Button {
            model.choose(mode)
        } label: {
            HStack(spacing: 7) {
                glyph(icon, selected ? color : muted)
                Text(title).font(headline).foregroundStyle(selected ? color : muted)
            }
            .frame(maxWidth: .infinity).frame(height: small ? 32 : 37)
            .background(selected ? color.opacity(0.16) : Color.clear, in: RoundedRectangle(cornerRadius: 10))
            .overlay(RoundedRectangle(cornerRadius: 10).stroke(selected ? color.opacity(0.48) : .clear, lineWidth: 1))
            .contentShape(Rectangle())
        }.disabled(model.reading.mode < 0)
            .accessibilityAddTraits(selected ? .isSelected : [])
            .help(mode == 2 ? "优先降低 CPU 和 GPU 频率，保留短时交互提速" : "按各簇负载和图形操作动态提速")
    }

    var modes: some View {
        HStack(spacing: 3) {
            modeButton(1, "正常", "waveform.path.ecg", cyan)
            modeButton(2, "省电", "leaf", mint)
        }
        .padding(3).background(card, in: RoundedRectangle(cornerRadius: 13))
    }

    func detailValue(_ title: String, _ value: Double, _ color: Color) -> some View {
        VStack(alignment: .trailing, spacing: 2) {
            Text(title).font(detail).foregroundStyle(muted)
            Text(pct(value, 1)).font(.system(size: 15, weight: .semibold, design: .rounded)).foregroundStyle(color)
        }.frame(minWidth: 55, alignment: .trailing)
    }

    func cluster(_ name: String, _ c: AcerCluster) -> some View {
        VStack(spacing: 5) {
            HStack(spacing: 4) {
                Text(name).font(.system(size: 12, weight: .bold)).foregroundStyle(muted)
                Spacer()
                Text(pct(c.percent, 1)).font(.system(size: 13, weight: .semibold))
            }
            HStack(spacing: 2) {
                Text(formatted(c.ghz, 2) + " GHz").font(detail)
                Spacer()
                Text(formatted(c.degrees, 0) + "°").font(detail)
            }.foregroundStyle(muted)
        }.padding(.horizontal, 10).padding(.vertical, small ? 6 : 9)
            .background(card, in: RoundedRectangle(cornerRadius: 10))
    }

    func cpu(_ r: AcerReading) -> some View {
        let history = model.recent
        let mean = history.isEmpty ? -1 : history.reduce(0.0) { $0 + $1.value } / Double(history.count)
        let peak = history.map(\.value).max() ?? -1
        return VStack(spacing: gap) {
            HStack(spacing: 7) {
                Text("CPU 活动量").font(headline)
                Text("频率加权").font(detail).foregroundStyle(accent)
                    .padding(.horizontal, 6).padding(.vertical, 3)
                    .background(accent.opacity(0.1), in: Capsule())
                    .help("每簇忙碌时间乘当时频率，再按 12 核全速折算。可比较同一操作的资源消耗，不能换算为瓦数。")
                Spacer()
                HStack(spacing: 0) {
                    ForEach([1, 5], id: \.self) { minutes in
                        let selected = model.period == minutes * 60
                        Button { model.period = minutes * 60 } label: {
                            Text("\(minutes) 分钟").font(detail)
                                .foregroundStyle(selected ? .white : muted)
                                .frame(width: 54, height: 21)
                                .background(selected ? Color.white.opacity(0.13) : .clear, in: Capsule())
                                .contentShape(Rectangle())
                        }.accessibilityAddTraits(selected ? .isSelected : [])
                    }
                }.padding(2).background(card, in: Capsule()).accessibilityLabel("时间范围")
            }
            HStack(alignment: .bottom, spacing: 15) {
                HStack(alignment: .firstTextBaseline, spacing: 3) {
                    Text(formatted(r.work)).font(.system(size: small ? 30 : 36, weight: .semibold, design: .rounded))
                    Text("%").font(.system(size: 18, weight: .medium, design: .rounded))
                }.foregroundStyle(accent)
                Spacer()
                detailValue("均值", mean, .white)
                detailValue("峰值", peak, amber)
            }
            VStack(spacing: 3) {
                Trend(items: history, time: r.time, period: model.period, accent: accent)
                    .frame(height: small ? 58 : 90)
                HStack {
                    Text(model.period == 60 ? "1 分钟前" : "5 分钟前")
                    Spacer()
                    Text("实际占用  " + pct(r.cpu, 1)).foregroundStyle(muted)
                }.font(detail).foregroundStyle(faint)
            }
            HStack(spacing: 7) {
                cluster("C0", r.c0)
                cluster("C1", r.c1)
                cluster("C2", r.c2)
            }.help("每簇 4 核，显示区间平均频率、原始占用和簇内最高温度")
        }.modifier(Pane(padding: inset))
    }

    func thermal(_ r: AcerReading) -> some View {
        let heat = r.throttle > 0 || r.soc >= 85 ? Color.orange : Color.white
        return VStack(spacing: gap) {
            HStack(spacing: 8) {
                glyph("square.3.layers.3d", accent)
                Text("Adreno GPU").font(headline)
                Spacer()
                Text(r.asleep > 0 ? "休眠" : formatted(Double(r.megahertz), 0) + " MHz").font(label)
                Text(formatted(r.gpuTemp) + "°").font(label).foregroundStyle(muted)
                Text(pct(r.gpu, 1)).font(headline).foregroundStyle(accent).frame(minWidth: 55, alignment: .trailing)
            }.help("频率为当前档位，GPU 占用由硬件忙碌时间的增量计算")
            HStack(spacing: 8) {
                glyph("film", r.videoFault != 0 ? amber : accent)
                Text("视频引擎").font(headline)
                Spacer()
                if r.videoFault != 0 {
                    Text("VPU 异常").font(label).foregroundStyle(amber)
                } else {
                    Text("硬解").font(label).foregroundStyle(muted)
                    Text(videoRate(r.decodeRate)).font(label).foregroundStyle(r.decodeRate > 0 ? accent : muted)
                    Text("硬编").font(label).foregroundStyle(muted).padding(.leading, 6)
                    Text(videoRate(r.encodeRate)).font(label).foregroundStyle(r.encodeRate > 0 ? accent : muted)
                }
            }.lineLimit(1).help("整机硬件解码和编码的每秒输出帧数。预读时可能超过播放帧率。0 表示本次采样没有新帧，横线表示暂无读数。")
            Divider().opacity(0.65)
            HStack(spacing: inset) {
                VStack(alignment: .leading, spacing: 5) {
                    Label("SoC 最高温", systemImage: "thermometer.medium").font(label).foregroundStyle(muted)
                    HStack(alignment: .firstTextBaseline, spacing: 4) {
                        Text(formatted(r.soc)).font(.system(size: 23, weight: .semibold, design: .rounded))
                        Text("°C").font(headline)
                        if r.throttle > 0 { Text("限频").font(detail).foregroundStyle(amber) }
                    }.foregroundStyle(heat)
                }.frame(maxWidth: .infinity, alignment: .leading)
                Divider().frame(height: 39).opacity(0.65)
                VStack(alignment: .leading, spacing: 5) {
                    HStack(spacing: 6) {
                        Label("风扇转速", systemImage: "fan").font(label).foregroundStyle(muted)
                        if let profile = coolingName(r.cooling) {
                            Text("EC " + profile).font(detail)
                                .foregroundStyle(r.cooling == 1 ? mint : muted)
                                .help("固件回读的散热档位 \(r.cooling)。风扇随温度自动起停")
                        }
                    }.lineLimit(1)
                    HStack(alignment: .firstTextBaseline, spacing: 5) {
                        Text(formatted(Double(r.fan), 0)).font(.system(size: 23, weight: .semibold, design: .rounded))
                        Text("RPM").font(label).foregroundStyle(muted)
                        if r.fan == 0 { Text("停转").font(detail).foregroundStyle(mint) }
                    }
                }.frame(maxWidth: .infinity, alignment: .leading)
            }
        }.modifier(Pane(padding: inset))
    }

    func memory(_ r: AcerReading) -> some View {
        let normal = r.pressure == 1
        let status = normal ? "正常" : r.pressure == 2 ? "偏高" : r.pressure >= 4 ? "高" : "未知"
        return VStack(spacing: small ? 7 : 9) {
            HStack(spacing: 8) {
                glyph("memorychip", muted)
                Text("内存").font(headline)
                chip("circle.fill", "压力\(status)", normal ? mint : r.pressure < 1 ? muted : amber)
                Spacer()
                Text(r.ram > 0 ? "\(formatted(Double(r.inUse) / 1073741824)) / \(r.ram >> 30) GB" : "—").font(headline)
            }
            GeometryReader { proxy in
                Capsule().fill(.white.opacity(0.085))
                Capsule().fill(normal ? accent : amber)
                    .frame(width: proxy.size.width * min(1, Double(r.inUse) / Double(max(1, r.ram))))
            }.frame(height: 5)
            HStack {
                Text("已压缩  " + (r.ram > 0 ? bytes(r.compressed) : "—"))
                Spacer()
                Text("已交换  " + bytes(r.swapped))
            }.font(label).foregroundStyle(muted)
        }.modifier(Pane(padding: inset))
    }

    func power(_ r: AcerReading) -> some View {
        Button(action: model.batterySettings) {
            HStack(spacing: 7) {
                glyph(r.connected == 1 ? "powerplug" : "battery.75percent", muted)
                Text(pct(Double(r.battery)))
                if r.charge > 0 {
                    Text("·").foregroundStyle(faint)
                    Text("上限 " + pct(Double(r.charge)))
                }
                Spacer()
                Text("电池设置").foregroundStyle(accent)
                glyph("chevron.right", accent, 11)
            }.font(label).foregroundStyle(muted).padding(.horizontal, 4).frame(height: 25)
                .contentShape(Rectangle())
        }
    }

    var body: some View {
        VStack(spacing: gap) {
            heading
            modes
            cpu(model.reading)
            thermal(model.reading)
            memory(model.reading)
            power(model.reading)
        }
        .padding(.horizontal, 15).padding(.top, 13).padding(.bottom, 12)
        .foregroundStyle(Color(white: 0.95)).monospacedDigit()
        .buttonStyle(.plain).background(base)
        .overlay(alignment: .top) {
            if !model.message.isEmpty {
                Text(model.message).font(label).padding(.horizontal, 14).padding(.vertical, 8)
                    .background(.regularMaterial, in: Capsule()).padding(.top, 15)
            }
        }
        .environment(\.colorScheme, .dark)
        .frame(width: 430)
    }
}
