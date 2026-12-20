// SPDX-License-Identifier: MIT
// Render all macOS icon sizes from a single vector drawing at build time.
import AppKit

let folder = URL(fileURLWithPath: CommandLine.arguments[1], isDirectory: true)
for size in [16, 32, 128, 256, 512] {
    for scale in [1, 2] {
        let pixels = size * scale
        let bitmap = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: pixels, pixelsHigh: pixels,
                                     bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true,
                                     isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
        let context = NSGraphicsContext(bitmapImageRep: bitmap)!
        NSGraphicsContext.current = context
        let g = context.cgContext
        g.scaleBy(x: CGFloat(pixels)/1024, y: CGFloat(pixels)/1024)
        let tile = NSBezierPath(roundedRect: NSRect(x: 100, y: 100, width: 824, height: 824),
                                xRadius: 188, yRadius: 188)
        g.saveGState()
        g.setShadow(offset: CGSize(width: 0, height: -14), blur: CGFloat(pixels)*0.025,
                    color: NSColor.black.withAlphaComponent(0.38).cgColor)
        NSColor.black.setFill()
        tile.fill()
        g.restoreGState()
        NSGradient(colors: [
            NSColor(srgbRed: 0.10, green: 0.46, blue: 0.68, alpha: 1),
            NSColor(srgbRed: 0.045, green: 0.20, blue: 0.38, alpha: 1),
            NSColor(srgbRed: 0.04, green: 0.10, blue: 0.21, alpha: 1)
        ])!.draw(in: tile, angle: -66)
        NSColor.white.withAlphaComponent(0.23).setStroke()
        tile.lineWidth = 5
        tile.stroke()
        if pixels >= 64 {
            let grid = NSBezierPath()
            for p in stride(from: 256, through: 768, by: 128) {
                grid.move(to: NSPoint(x: p, y: 213))
                grid.line(to: NSPoint(x: p, y: 811))
                grid.move(to: NSPoint(x: 213, y: p))
                grid.line(to: NSPoint(x: 811, y: p))
            }
            NSColor.white.withAlphaComponent(0.11).setStroke()
            grid.lineWidth = 6
            grid.stroke()
        }
        let trace = NSBezierPath()
        trace.move(to: NSPoint(x: 209, y: 482))
        for (x, y) in [(319,482),(433,735),(583,298),(682,536),(809,536)] {
            trace.line(to: NSPoint(x: x, y: y))
        }
        trace.lineWidth = pixels <= 32 ? 88 : 72
        trace.lineCapStyle = .round
        trace.lineJoinStyle = .round
        NSColor(srgbRed: 0.45, green: 0.99, blue: 0.88, alpha: 1).setStroke()
        trace.stroke()
        NSColor.white.setFill()
        NSBezierPath(ovalIn: NSRect(x: 749, y: 476, width: 120, height: 120)).fill()
        NSGraphicsContext.current = nil
        let name = "icon_\(size)x\(size)\(scale == 2 ? "@2x" : "").png"
        try bitmap.representation(using: .png, properties: [:])!.write(to: folder.appendingPathComponent(name))
    }
}
