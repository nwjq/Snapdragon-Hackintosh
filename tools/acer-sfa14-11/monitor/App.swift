// SPDX-License-Identifier: MIT
import AppKit
import SwiftUI

@main @MainActor
final class ControlPanel: NSObject, NSApplicationDelegate, NSWindowDelegate {
    let monitor = Monitor()
    private var window: NSWindow!
    private var compact: Bool?

    static func main() {
        let app = NSApplication.shared
        let delegate = ControlPanel()
        app.setActivationPolicy(.regular)
        app.delegate = delegate
        withExtendedLifetime(delegate) { app.run() }
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        let mainMenu = NSMenu()
        let appMenu = NSMenu()
        appMenu.addItem(withTitle: "复制当前读数", action: #selector(copyMetrics), keyEquivalent: "c").target = self
        appMenu.addItem(withTitle: "窗口置顶", action: #selector(pinWindow), keyEquivalent: "p").target = self
        appMenu.addItem(.separator())
        appMenu.addItem(withTitle: "隐藏控制台", action: #selector(NSApplication.hide(_:)), keyEquivalent: "h")
        appMenu.addItem(withTitle: "关闭窗口", action: #selector(NSWindow.performClose(_:)), keyEquivalent: "w")
        appMenu.addItem(withTitle: "退出控制台", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        mainMenu.addItem(NSMenuItem())
        mainMenu.items.first?.submenu = appMenu
        NSApp.mainMenu = mainMenu

        let w = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 430, height: 600),
                         styleMask: [.titled, .closable, .miniaturizable], backing: .buffered, defer: true)
        w.title = "宏碁控制台"
        w.appearance = NSAppearance(named: .darkAqua)
        w.backgroundColor = NSColor(base)
        w.titlebarAppearsTransparent = true
        w.isMovableByWindowBackground = true
        w.isReleasedWhenClosed = false
        w.delegate = self
        monitor.window = w
        window = w
        fitScreen()
        w.center()
        w.setFrameAutosaveName("AcerMonitor")
        keepVisible()
        w.makeKeyAndOrderFront(nil)
        NSApp.activate(ignoringOtherApps: true)
        monitor.run(true)
    }

    // Adapt the content when switching to the 715-point desktop while open.
    private func fitScreen() {
        guard let window, let screen = window.screen ?? NSScreen.main else { return }
        let small = screen.visibleFrame.height < 760
        guard compact != small else { keepVisible(); return }
        compact = small
        let view = NSHostingView(rootView: Panel(model: monitor, small: small))
        let size = view.fittingSize
        view.sizingOptions = []
        let topLeft = NSPoint(x: window.frame.minX, y: window.frame.maxY)
        window.contentView = view
        window.setContentSize(size)
        window.setFrameTopLeftPoint(topLeft)
        keepVisible()
    }
    // AppKit constrains the title bar, but allows the footer behind the Dock.
    private func keepVisible() {
        guard let window, let bounds = (window.screen ?? NSScreen.main)?.visibleFrame else { return }
        var frame = window.frame
        frame.origin.x = max(bounds.minX, min(frame.minX, bounds.maxX - frame.width))
        frame.origin.y = min(bounds.maxY - frame.height, max(bounds.minY, frame.minY))
        if frame != window.frame { window.setFrame(frame, display: true) }
    }
    func applicationDidChangeScreenParameters(_ notification: Notification) {
        // Wait for WindowServer to reposition the window for the new mode.
        DispatchQueue.main.async { [weak self] in self?.fitScreen() }
    }
    func windowDidChangeScreen(_ notification: Notification) { fitScreen() }
    func windowDidChangeOcclusionState(_ notification: Notification) {
        monitor.run(window?.occlusionState.contains(.visible) == true)
    }
    func windowWillClose(_ notification: Notification) { monitor.run(false) }
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows: Bool) -> Bool {
        window.deminiaturize(nil)
        window.makeKeyAndOrderFront(nil)
        return true
    }
    @objc func copyMetrics() { monitor.copyStats() }
    @objc func pinWindow() { monitor.pin() }
}
