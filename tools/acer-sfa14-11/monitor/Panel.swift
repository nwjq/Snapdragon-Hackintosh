// SPDX-License-Identifier: MIT
import SwiftUI

private let blue = Color(red: 0.25, green: 0.56, blue: 1)
private let mint = Color(red: 0.24, green: 0.82, blue: 0.50)
private let teal = Color(red: 0.33, green: 0.78, blue: 0.86)
private let amber = Color(red: 1, green: 0.65, blue: 0.26)
private let soft = Color(white: 0.72)
private let faint = Color(white: 0.52)
let panelBase = Color(red: 0.090, green: 0.100, blue: 0.122)

private let small = Font.system(size: 11, weight: .medium)
private let body13 = Font.system(size: 12.5, weight: .semibold)

private func heat(_ degrees: Double) -> Color {
    degrees < 0 ? soft : degrees >= 85 ? .red : degrees >= 70 ? amber : .white
}

private struct Card<Content: View>: View {
    @ViewBuilder let content: Content
    var body: some View {
        VStack(alignment: .leading, spacing: 8) { content }
            .padding(.horizontal, 12).padding(.vertical, 10)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(.white.opacity(0.045), in: RoundedRectangle(cornerRadius: 13))
            .overlay(RoundedRectangle(cornerRadius: 13).stroke(.white.opacity(0.075), lineWidth: 0.8))
    }
}

private struct Bar: View {
    let value: Double
    let color: Color
    var height: CGFloat = 4
    var mark: Double = -1
    var body: some View {
        GeometryReader { g in
            Capsule().fill(.white.opacity(0.10))
            Capsule().fill(color).frame(width: g.size.width * min(1, max(0, value / 100)))
            if mark > 0 && mark < 100 {
                Capsule().fill(.white.opacity(0.75)).frame(width: 2, height: height + 4)
                    .offset(x: g.size.width * mark / 100 - 1, y: -2)
            }
        }.frame(height: height)
    }
}

private struct Tag: View {
    let text: String
    let color: Color
    init(_ text: String, _ color: Color) { self.text = text; self.color = color }
    var body: some View {
        Text(text).font(.system(size: 10, weight: .semibold)).foregroundStyle(color)
            .padding(.horizontal, 6).padding(.vertical, 2.5)
            .background(color.opacity(0.14), in: Capsule())
    }
}

private struct Choice<Value: Hashable>: View {
    let items: [(Value, String)]
    let selected: Value
    let pick: (Value) -> Void
    var body: some View {
        HStack(spacing: 2) {
            ForEach(items, id: \.0) { value, title in
                Button { pick(value) } label: {
                    Text(title).font(small).foregroundStyle(value == selected ? .white : soft)
                        .padding(.horizontal, 9).frame(height: 20)
                        .background(value == selected ? Color.white.opacity(0.15) : .clear, in: Capsule())
                        .contentShape(Rectangle())
                }.accessibilityAddTraits(value == selected ? .isSelected : [])
            }
        }.padding(2).background(.white.opacity(0.05), in: Capsule())
    }
}

/// One line over time. The cursor shows the value under the pointer.
struct Trend: View {
    let items: [PointInTime]
    let time: Double
    let period: Int
    let curve: Curve
    let color: Color
    @State private var pointer: CGFloat?

    private func value(_ p: PointInTime) -> Double { curve == .watts ? p.watts : p.work }
    private func text(_ v: Double) -> String { curve == .watts ? formatted(v) + " W" : pct(v, 1) }

    var body: some View {
        let known = items.filter { value($0) >= 0 }
        let peak = known.map(value).max() ?? 0
        let steps: [Double] = curve == .watts ? [5, 10, 20, 30, 40, 60, 80, 120] : [4, 10, 20, 40, 60, 80, 100]
        let top = steps.first { $0 >= peak * 1.08 } ?? steps.last!
        Canvas { ctx, size in
            let width = size.width - 34, height = size.height - 12
            func place(_ p: PointInTime) -> CGPoint {
                CGPoint(x: width * (1 - (time - p.date) / Double(period)), y: 6 + height * (1 - value(p) / top))
            }
            for i in 0...2 {
                let y = 6 + height * CGFloat(i) / 2
                var line = Path()
                line.move(to: CGPoint(x: 0, y: y))
                line.addLine(to: CGPoint(x: width, y: y))
                ctx.stroke(line, with: .color(.white.opacity(0.10)),
                           style: StrokeStyle(lineWidth: 0.8, dash: i == 2 ? [] : [3, 4]))
                let mark = top * Double(2 - i) / 2
                let label = curve == .watts ? formatted(mark, mark == mark.rounded() ? 0 : 1) + "W" : pct(mark)
                ctx.draw(Text(label).font(.system(size: 10)).foregroundColor(faint),
                         at: CGPoint(x: size.width, y: y), anchor: .trailing)
            }
            // Split where samples stopped (sleep, quit) instead of drawing across the gap.
            var runs = [[CGPoint]](), last: PointInTime?
            let stride = max(1, known.count / 300)
            for (i, p) in known.enumerated() where i % stride == 0 || i == known.count - 1 {
                if let last, p.date - last.date <= Double(stride) * 5 + 8 { runs[runs.count - 1].append(place(p)) }
                else { runs.append([place(p)]) }
                last = p
            }
            for run in runs where run.count > 1 {
                var line = Path()
                line.addLines(run)
                var area = line
                area.addLine(to: CGPoint(x: run.last!.x, y: height + 6))
                area.addLine(to: CGPoint(x: run[0].x, y: height + 6))
                area.closeSubpath()
                ctx.fill(area, with: .linearGradient(Gradient(colors: [color.opacity(0.30), color.opacity(0.02)]),
                                                     startPoint: .zero, endPoint: CGPoint(x: 0, y: height + 6)))
                ctx.stroke(line, with: .color(color), style: StrokeStyle(lineWidth: 1.8, lineCap: .round, lineJoin: .round))
            }
            func dot(_ p: CGPoint) {
                ctx.fill(Path(ellipseIn: CGRect(x: p.x - 5, y: p.y - 5, width: 10, height: 10)), with: .color(color.opacity(0.25)))
                ctx.fill(Path(ellipseIn: CGRect(x: p.x - 2.7, y: p.y - 2.7, width: 5.4, height: 5.4)), with: .color(.white))
            }
            if let pointer, let hit = known.min(by: { abs(place($0).x - pointer) < abs(place($1).x - pointer) }) {
                let p = place(hit)
                var line = Path()
                line.move(to: CGPoint(x: p.x, y: 6))
                line.addLine(to: CGPoint(x: p.x, y: height + 6))
                ctx.stroke(line, with: .color(.white.opacity(0.35)), lineWidth: 1)
                dot(p)
                let ago = Int(time - hit.date)
                let when = ago < 2 ? "现在" : ago < 60 ? "\(ago) 秒前" : "\(ago / 60) 分 \(ago % 60) 秒前"
                ctx.draw(Text("\(text(value(hit)))  \(when)").font(.system(size: 10.5, weight: .semibold)).foregroundColor(.white),
                         at: CGPoint(x: min(width - 58, max(58, p.x)), y: 12))
            } else if let p = known.last, time - p.date < 8 {
                dot(place(p))
            }
        }
        .onContinuousHover { phase in
            if case .active(let at) = phase { pointer = at.x } else { pointer = nil }
        }
        .overlay {
            if known.isEmpty {
                Text(curve == .watts ? "接电源时读不到整机功耗，拔掉电源后开始记录" : "正在采样")
                    .font(small).foregroundStyle(faint).padding(.trailing, 34)
            }
        }
        .accessibilityLabel(curve == .watts ? "整机功耗曲线" : "CPU 活动量曲线")
    }
}

struct Panel: View {
    @ObservedObject var model: Monitor

    private func icon(_ name: String, _ color: Color = soft, _ size: CGFloat = 13) -> some View {
        Image(systemName: name).font(.system(size: size, weight: .semibold)).foregroundStyle(color)
    }
    private func title(_ symbol: String, _ text: String, _ color: Color = soft) -> some View {
        HStack(spacing: 6) {
            icon(symbol, color, 12).frame(width: 16)
            Text(text).font(body13)
        }
    }
    private func tool(_ name: String, _ help: String, on: Bool = false, _ action: @escaping () -> Void) -> some View {
        Button(action: action) {
            icon(name, on ? blue : soft, 12).frame(width: 27, height: 27)
                .background(on ? blue.opacity(0.18) : .white.opacity(0.06), in: RoundedRectangle(cornerRadius: 8))
                .contentShape(Rectangle())
        }.help(help).accessibilityLabel(help)
    }

    private var header: some View {
        HStack(spacing: 10) {
            icon("cpu", .white, 17).frame(width: 34, height: 34)
                .background(LinearGradient(colors: [blue, teal], startPoint: .topLeading, endPoint: .bottomTrailing),
                            in: RoundedRectangle(cornerRadius: 9))
            VStack(alignment: .leading, spacing: 1) {
                Text("宏碁控制台").font(.system(size: 15, weight: .bold))
                Text(model.reading.mode < 0 ? "当前系统未提供宏碁调度接口" : "非凡 Pro AI · 骁龙 X Elite")
                    .font(small).foregroundStyle(model.reading.mode < 0 ? amber : soft)
            }
            Spacer()
            tool(model.pinned ? "pin.fill" : "pin", model.pinned ? "取消置顶" : "置顶，点别处也不收起", on: model.pinned) { model.pinned.toggle() }
            tool("xmark", "收起") { model.close?() }
        }
    }

    private func modeButton(_ mode: Int32, _ text: String, _ symbol: String, _ color: Color, _ help: String) -> some View {
        let on = model.reading.mode == mode
        return Button { model.choose(mode) } label: {
            HStack(spacing: 6) {
                icon(symbol, on ? color : soft, 12)
                Text(text).font(body13).foregroundStyle(on ? color : soft)
            }
            .frame(maxWidth: .infinity).frame(height: 32)
            .background(on ? color.opacity(0.16) : .white.opacity(0.04), in: RoundedRectangle(cornerRadius: 9))
            .overlay(RoundedRectangle(cornerRadius: 9).stroke(on ? color.opacity(0.65) : .clear, lineWidth: 1.2))
            .contentShape(Rectangle())
        }
        .disabled(model.reading.mode < 0).help(help).accessibilityAddTraits(on ? .isSelected : [])
    }

    private var modes: some View {
        Card {
            HStack(spacing: 8) {
                modeButton(1, "正常", "bolt.fill", blue, "按负载动态提速，优先流畅")
                modeButton(2, "省电", "leaf.fill", mint, "优先降低 CPU 和 GPU 频率，风扇策略改为节能")
            }
        }
    }

    private func stat(_ name: String, _ value: String, _ color: Color = .white) -> some View {
        VStack(alignment: .trailing, spacing: 1) {
            Text(name).font(.system(size: 10, weight: .medium)).foregroundStyle(faint)
            Text(value).font(.system(size: 12.5, weight: .bold, design: .rounded)).foregroundStyle(color)
        }
        .padding(.horizontal, 9).padding(.vertical, 5)
        .background(.white.opacity(0.05), in: RoundedRectangle(cornerRadius: 8))
    }

    private func cluster(_ name: String, _ c: AcerCluster) -> some View {
        VStack(spacing: 5) {
            HStack {
                Text(name).foregroundStyle(soft)
                Spacer()
                Text(pct(c.percent))
            }.font(.system(size: 11.5, weight: .bold))
            Bar(value: c.percent, color: c.percent >= 70 ? amber : c.percent >= 35 ? blue : mint)
            HStack {
                Text(formatted(c.ghz, 2) + "G")
                Spacer()
                Text(formatted(c.degrees, 0) + "°").foregroundStyle(heat(c.degrees) == .white ? soft : heat(c.degrees))
            }.font(small).foregroundStyle(soft)
        }
        .padding(8).background(.white.opacity(0.045), in: RoundedRectangle(cornerRadius: 9))
    }

    private var performance: some View {
        let r = model.reading, curve = model.shownCurve, watts = curve == .watts
        let color = watts ? blue : teal
        let values = model.recent.map { watts ? $0.watts : $0.work }.filter { $0 >= 0 }
        let mean = values.isEmpty ? -1 : values.reduce(0, +) / Double(values.count)
        let now = watts ? r.systemWatts : r.work
        func shown(_ v: Double) -> String { watts ? (v < 0 ? "—" : formatted(v) + "W") : pct(v, 1) }
        return Card {
            HStack(alignment: .top) {
                VStack(alignment: .leading, spacing: 3) {
                    HStack(spacing: 7) {
                        title(watts ? "bolt.fill" : "waveform.path.ecg", watts ? "整机功耗" : "CPU 活动量", color)
                        Tag(watts ? "电池实测" : "频率加权", watts ? mint : teal)
                    }
                    HStack(alignment: .firstTextBaseline, spacing: 4) {
                        Text(formatted(now)).font(.system(size: 30, weight: .bold, design: .rounded)).foregroundStyle(color)
                        Text(watts ? "W" : "%").font(.system(size: 15, weight: .semibold)).foregroundStyle(soft)
                    }
                }
                Spacer()
                stat("均值", shown(mean))
                stat("峰值", shown(values.max() ?? -1), amber)
            }
            HStack {
                Choice(items: [(60, "1 分钟"), (300, "5 分钟"), (1800, "30 分钟")], selected: model.period) { model.period = $0 }
                Spacer()
                Choice(items: [(Curve.watts, "功耗"), (.work, "活动量")], selected: curve) { model.curve = $0 }
            }
            Trend(items: model.recent, time: r.time, period: model.period, curve: curve, color: color).frame(height: 60)
            HStack(spacing: 7) {
                cluster("C0", r.c0)
                cluster("C1", r.c1)
                cluster("C2", r.c2)
            }.help("每簇 4 核：占用、区间平均频率和簇内最高温度")
            VStack(spacing: 5) {
                line("CPU 占用", pct(r.cpu, 1))
                line("GPU", r.asleep > 0 ? "休眠" : "\(pct(r.gpu, 1)) · \(formatted(Double(r.megahertz), 0)) MHz · \(formatted(r.gpuTemp, 0))°")
                if r.videoFault != 0 {
                    line("视频引擎", "异常", amber)
                } else {
                    line("视频引擎", r.decodeRate <= 0 && r.encodeRate <= 0 ? "空闲"
                         : "硬解 \(videoRate(r.decodeRate))" + (r.encodeRate > 0 ? " · 硬编 \(videoRate(r.encodeRate))" : ""),
                         r.decodeRate > 0 || r.encodeRate > 0 ? teal : soft)
                }
            }
        }
    }

    private func line(_ name: String, _ value: String, _ color: Color = Color(white: 0.9)) -> some View {
        HStack {
            Text(name).foregroundStyle(faint)
            Spacer()
            Text(value).foregroundStyle(color)
        }.font(small)
    }

    private func box<Content: View>(_ name: String, @ViewBuilder _ content: () -> Content) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            Text(name).font(small).foregroundStyle(faint)
            content()
        }
        .frame(maxWidth: .infinity, alignment: .leading).padding(.horizontal, 10).padding(.vertical, 8)
        .background(.white.opacity(0.045), in: RoundedRectangle(cornerRadius: 9))
    }

    private var thermal: some View {
        let r = model.reading
        let hottest = [("C0", r.c0.degrees), ("C1", r.c1.degrees), ("C2", r.c2.degrees), ("GPU", r.gpuTemp)].max { $0.1 < $1.1 }
        return Card {
            HStack {
                title("fan.fill", "散热", teal)
                Spacer()
                if r.throttle > 0 { Tag("正在限频", amber) }
                if let name = coolingName(r.cooling) {
                    Tag("EC " + name, r.cooling == 1 ? mint : blue)
                        .help("固件实际采用的档位 \(r.cooling)。由调度模式和是否接电决定，风扇随温度起停。")
                }
            }
            HStack(spacing: 8) {
                box("风扇转速") {
                    HStack(alignment: .firstTextBaseline, spacing: 4) {
                        Text(formatted(Double(r.fan), 0)).font(.system(size: 23, weight: .bold, design: .rounded))
                            .foregroundStyle(r.fan == 0 ? mint : r.fan > 3500 ? amber : .white)
                        Text("RPM").font(small).foregroundStyle(soft)
                    }
                    Text(r.fan < 0 ? "未读到" : r.fan == 0 ? "停转，静音" : r.fan < 2600 ? "低速" : r.fan < 3500 ? "中速" : "高速")
                        .font(small).foregroundStyle(r.fan == 0 ? mint : soft)
                }
                box("芯片最高温") {
                    HStack(alignment: .firstTextBaseline, spacing: 3) {
                        Text(formatted(r.soc)).font(.system(size: 23, weight: .bold, design: .rounded)).foregroundStyle(heat(r.soc))
                        Text("°C").font(small).foregroundStyle(soft)
                    }
                    Text(hottest.map { $0.1 < 0 ? "未读到" : "最热 \($0.0)" } ?? "").font(small).foregroundStyle(soft)
                }
            }
        }
    }

    private var battery: some View {
        let r = model.reading
        let state = r.connected < 0 ? "未读到" : r.onBattery ? "使用电池" : r.charging == 1 ? "正在充电" : "接电，未充电"
        let color = r.onBattery ? (r.battery <= 20 && r.battery >= 0 ? .red : amber) : mint
        return Card {
            HStack {
                title("battery.75percent", "电池", mint)
                Spacer()
                Button(action: model.batterySettings) {
                    HStack(spacing: 3) {
                        Text(r.charge > 0 && r.charge < 100 ? "充电上限 \(r.charge)%" : "充电上限").font(small)
                        icon("chevron.right", blue, 9)
                    }.foregroundStyle(blue).contentShape(Rectangle())
                }.help("上限由 macOS 管理，在系统设置中修改")
            }
            HStack(alignment: .firstTextBaseline, spacing: 8) {
                Text(pct(Double(r.battery))).font(.system(size: 25, weight: .bold, design: .rounded))
                Tag(state, color)
                Spacer()
                if r.systemWatts >= 0 {
                    Text("−\(formatted(r.systemWatts)) W").font(body13).foregroundStyle(soft)
                } else if r.chargeWatts >= 0 {
                    Text("+\(formatted(r.chargeWatts)) W").font(body13).foregroundStyle(mint)
                }
            }
            Bar(value: Double(r.battery), color: r.battery <= 20 ? .red : mint, height: 7, mark: Double(r.charge))
            HStack {
                if r.onBattery, let left = duration(r.minutes) { Text("约可用 " + left) }
                else if r.charging == 1, let left = duration(r.minutes) { Text("约 " + left + "充满") }
                Spacer()
                Text(["\(formatted(Double(r.millivolts) / 1000, 2)) V", "\(formatted(r.cellTemp)) °C",
                      "健康 \(pct(Double(r.health)))", "循环 \(r.cycles) 次"].joined(separator: " · "))
            }.font(small).foregroundStyle(faint)
        }
    }

    private var memory: some View {
        let r = model.reading
        let status = r.pressure == 1 ? "压力正常" : r.pressure == 2 ? "压力偏高" : r.pressure >= 4 ? "压力高" : "未知"
        return Card {
            HStack {
                title("memorychip", "内存")
                Tag(status, r.pressure == 1 ? mint : r.pressure < 1 ? soft : amber)
                Spacer()
                Text(r.ram > 0 ? "\(formatted(Double(r.inUse) / 1073741824)) / \(r.ram >> 30) GB" : "—").font(body13)
            }
            Bar(value: 100 * Double(r.inUse) / Double(max(1, r.ram)), color: r.pressure <= 1 ? blue : amber, height: 5)
            HStack {
                Text("已压缩 " + (r.ram > 0 ? bytes(r.compressed) : "—"))
                Spacer()
                Text("已交换 " + bytes(r.swapped))
            }.font(small).foregroundStyle(faint)
        }
    }

    private var more: some View {
        Card {
            Button { model.showMore.toggle() } label: {
                HStack {
                    title("slider.horizontal.3", "录制与偏好")
                    Spacer()
                    if model.recording != nil { Tag("录制中", .red) }
                    icon(model.showMore ? "chevron.up" : "chevron.down", faint, 10)
                }.contentShape(Rectangle())
            }
            if model.showMore {
                Divider().opacity(0.5)
                HStack {
                    VStack(alignment: .leading, spacing: 1) {
                        Text("录制读数").font(small)
                        Text("每秒一行，停止后选位置存成表格").font(.system(size: 10)).foregroundStyle(faint)
                    }
                    Spacer()
                    Button(action: model.toggleRecording) {
                        Text(model.recording == nil ? "开始录制" : "停止并保存").font(small)
                            .foregroundStyle(model.recording == nil ? blue : .red)
                            .padding(.horizontal, 10).frame(height: 24)
                            .background((model.recording == nil ? blue : .red).opacity(0.16), in: RoundedRectangle(cornerRadius: 7))
                    }
                }
                HStack {
                    Text("菜单栏显示").font(small)
                    Spacer()
                    Picker("", selection: $model.label) {
                        ForEach(BarLabel.allCases, id: \.self) { Text($0.title).tag($0) }
                    }.labelsHidden().controlSize(.small).fixedSize()
                }
                HStack {
                    Text("登录时打开").font(small)
                    Spacer()
                    Toggle("", isOn: Binding(get: { model.openAtLogin }, set: { _ in model.toggleLogin() }))
                        .labelsHidden().toggleStyle(.switch).controlSize(.mini)
                }
            }
        }
    }

    private var footer: some View {
        HStack {
            Button(action: model.copyStats) {
                Label("复制读数", systemImage: "doc.on.doc").contentShape(Rectangle())
            }
            Spacer()
            Button { NSApp.terminate(nil) } label: {
                Label("退出", systemImage: "power").contentShape(Rectangle())
            }
        }.font(small).foregroundStyle(soft).padding(.horizontal, 4)
    }

    var sections: some View {
        VStack(spacing: 7) {
            modes
            performance
            thermal
            battery
            memory
            more.id("more")
        }
    }

    /// `scrolls` is false only when measuring or drawing the full height.
    var scrolls = true
    var body: some View {
        VStack(spacing: 8) {
            header
            if scrolls {
                ScrollViewReader { place in
                    ScrollView(showsIndicators: false) { sections }
                        .onChange(of: model.showMore) { _, open in
                            // Let the new rows take their size before moving to them.
                            if open { DispatchQueue.main.async { withAnimation { place.scrollTo("more", anchor: .bottom) } } }
                        }
                }
            } else {
                sections
            }
            footer
        }
        .padding(12).frame(width: 384)
        .monospacedDigit().buttonStyle(.plain).foregroundStyle(Color(white: 0.95))
        .background(panelBase)
        .overlay(alignment: .top) {
            if !model.message.isEmpty {
                Text(model.message).font(small).padding(.horizontal, 13).padding(.vertical, 8)
                    .background(Color(white: 0.24), in: Capsule()).padding(.top, 14)
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: 16))
        .overlay(RoundedRectangle(cornerRadius: 16).strokeBorder(.white.opacity(0.13), lineWidth: 1))
        .environment(\.colorScheme, .dark)
    }
}
