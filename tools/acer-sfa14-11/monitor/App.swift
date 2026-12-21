// SPDX-License-Identifier: MIT
import AppKit
import Combine
import SwiftUI

private final class FloatingPanel: NSPanel {
    override var canBecomeKey: Bool { true }
}

@main @MainActor
final class ControlPanel: NSObject, NSApplicationDelegate, NSWindowDelegate {
    private let monitor: Monitor
    private var item: NSStatusItem!
    private var panel: FloatingPanel!
    private var closedAt = 0.0
    private var shownSymbol = ""
    private var changes: AnyCancellable?

    init(monitor: Monitor) { self.monitor = monitor }

    static func main() {
        let app = NSApplication.shared
        let args = CommandLine.arguments
        if let i = args.firstIndex(of: "--draw"), i + 1 < args.count { return draw(to: args[i + 1], battery: !args.contains("--adapter")) }
        let delegate = ControlPanel(monitor: Monitor())
        app.setActivationPolicy(.accessory)
        app.delegate = delegate
        withExtendedLifetime(delegate) { app.run() }
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        item = NSStatusBar.system.statusItem(withLength: NSStatusItem.variableLength)
        item.autosaveName = "AcerMonitor"
        item.button?.target = self
        item.button?.action = #selector(clicked)
        item.button?.sendAction(on: [.leftMouseDown, .rightMouseDown])
        item.button?.imagePosition = .imageLeading
        item.button?.font = .monospacedDigitSystemFont(ofSize: 12, weight: .medium)

        panel = FloatingPanel(contentRect: .zero, styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: true)
        panel.isOpaque = false
        panel.backgroundColor = .clear
        panel.hasShadow = true
        panel.isMovableByWindowBackground = true
        panel.hidesOnDeactivate = false
        panel.isReleasedWhenClosed = false
        panel.level = .floating
        panel.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        panel.delegate = self
        let view = NSHostingView(rootView: Panel(model: monitor))
        view.sizingOptions = []
        panel.contentView = view

        monitor.close = { [weak self] in self?.hide() }
        monitor.onRead = { [weak self] in self?.updateItem() }
        // The section below can fold, and the message or the display size can change.
        changes = monitor.$showMore.dropFirst().receive(on: RunLoop.main).sink { [weak self] _ in self?.fit() }
        updateItem()
        monitor.run(visible: false)
        // The menu bar places a new item a moment after launch.
        if CommandLine.arguments.contains("--open") {
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.6) { [weak self] in self?.show() }
        }
    }

    private func updateItem() {
        guard let button = item.button else { return }
        let r = monitor.reading
        var symbol = "cpu", text = ""
        switch monitor.label {
        case .power:
            symbol = r.onBattery ? "battery.75percent" : r.charging == 1 ? "battery.100percent.bolt" : "powerplug.fill"
            text = r.battery < 0 ? "" : "\(r.battery)%"
            if r.systemWatts >= 0 { text += " · \(formatted(r.systemWatts))W" }
        case .heat:
            symbol = "fan.fill"
            text = "\(formatted(r.soc, 0))°"
            if r.fan > 0 { text += " · \(r.fan)" }
        case .load:
            text = pct(r.cpu)
        case .icon: break
        }
        if button.title != text { button.title = text }
        if shownSymbol != symbol {
            button.image = NSImage(systemSymbolName: symbol, accessibilityDescription: "宏碁控制台")
            shownSymbol = symbol
        }
    }

    @objc private func clicked() {
        if NSApp.currentEvent?.type == .rightMouseDown { return menu() }
        // A click on the item first takes focus away and closes the panel.
        if panel.isVisible { hide() } else if ProcessInfo.processInfo.systemUptime - closedAt > 0.25 { show() }
    }

    private func menu() {
        let menu = NSMenu()
        func add(_ title: String, _ action: Selector, on: Bool = false, tag: Int = 0) {
            let entry = menu.addItem(withTitle: title, action: action, keyEquivalent: "")
            entry.target = self
            entry.state = on ? .on : .off
            entry.tag = tag
        }
        add("正常", #selector(pickMode), on: monitor.reading.mode == 1, tag: 1)
        add("省电", #selector(pickMode), on: monitor.reading.mode == 2, tag: 2)
        menu.addItem(.separator())
        add("打开控制台", #selector(showPanel))
        add("复制当前读数", #selector(copyStats))
        menu.addItem(.separator())
        add("退出", #selector(quit))
        item.menu = menu
        item.button?.performClick(nil)
        item.menu = nil
    }
    @objc private func pickMode(_ sender: NSMenuItem) { monitor.choose(Int32(sender.tag)) }
    @objc private func showPanel() { show() }
    @objc private func copyStats() { monitor.copyStats() }
    @objc private func quit() { NSApp.terminate(nil) }

    private func bounds() -> NSRect {
        (item.button?.window?.screen ?? NSScreen.main)?.visibleFrame ?? NSRect(x: 0, y: 0, width: 1144, height: 700)
    }
    private func fullHeight() -> CGFloat {
        NSHostingView(rootView: Panel(model: monitor, scrolls: false)).fittingSize.height
    }
    /// Keep the top edge still while the height changes.
    private func fit() {
        guard panel.isVisible else { return }
        let area = bounds()
        let height = min(fullHeight(), area.height - 12)
        var frame = panel.frame
        frame.origin.y = max(area.minY + 6, frame.maxY - height)
        frame.size.height = height
        panel.setFrame(frame, display: true)
    }
    private func show() {
        let area = bounds()
        let size = NSSize(width: 384, height: min(fullHeight(), area.height - 12))
        if !panel.isVisible {
            let button = item.button?.window?.frame ?? NSRect(x: area.maxX, y: area.maxY, width: 0, height: 0)
            let x = min(area.maxX - size.width - 8, max(area.minX + 8, button.midX - size.width / 2))
            panel.setFrame(NSRect(x: x, y: area.maxY - size.height - 6, width: size.width, height: size.height), display: true)
        }
        panel.makeKeyAndOrderFront(nil)
        monitor.run(visible: true)
    }
    private func hide() {
        guard panel.isVisible else { return }
        panel.orderOut(nil)
        closedAt = ProcessInfo.processInfo.systemUptime
        monitor.run(visible: false)
    }

    func windowDidResignKey(_ notification: Notification) { if !monitor.pinned { hide() } }
    func windowDidChangeOcclusionState(_ notification: Notification) {
        if panel.isVisible { monitor.run(visible: panel.occlusionState.contains(.visible)) }
    }
    func applicationDidChangeScreenParameters(_ notification: Notification) {
        DispatchQueue.main.async { [weak self] in self?.fit() }
    }
    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows: Bool) -> Bool {
        show()
        return false
    }

    /// Draw the panel with sample values, to check the layout without the laptop.
    private static func draw(to path: String, battery: Bool) {
        var r = AcerReading()
        r.time = 2000
        r.cpu = 18.2; r.work = 12.4; r.soc = 58.4; r.gpu = 21.5; r.gpuTemp = 52; r.megahertz = 687
        r.c0 = AcerCluster(percent: 40, ghz: 2.71, degrees: 58.4)
        r.c1 = AcerCluster(percent: 13, ghz: 1.67, degrees: 53)
        r.c2 = AcerCluster(percent: 4, ghz: 0.71, degrees: 51)
        r.decodeRate = 60; r.mode = 1; r.fan = 2310; r.cooling = 3; r.pressure = 1
        r.ram = 32 << 30; r.inUse = 13_400 << 20; r.compressed = 210 << 20
        r.battery = 82; r.connected = battery ? 0 : 1; r.charging = battery ? 0 : 1
        r.charge = 95; r.resume = 90; r.millivolts = 11848; r.milliamps = battery ? -1210 : 1650
        r.minutes = 171; r.cycles = 3; r.health = 91; r.cellTemp = 35.5
        let points = (0..<240).map { i -> PointInTime in
            let x = Double(i), bump = exp(-pow((x - 212) / 6, 2))
            return PointInTime(date: 1761 + x, work: 7 + 3 * sin(x / 5) + 22 * bump,
                               watts: battery ? 13 + 1.6 * sin(x / 7) + 9 * bump : -1, mode: 1)
        }
        let model = Monitor(preview: r, samples: points)
        model.showMore = CommandLine.arguments.contains("--more")
        let image = ImageRenderer(content: Panel(model: model, scrolls: false))
        image.scale = 2
        guard let cg = image.cgImage else { exit(1) }
        try? NSBitmapImageRep(cgImage: cg).representation(using: .png, properties: [:])?.write(to: URL(fileURLWithPath: path))
    }
}
