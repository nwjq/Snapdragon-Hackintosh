// B04. Compare the same keys in fixed-camera PNG samples with the display brightness held constant.
// Coordinates are pixels from the top-left. Exclude the screen, power LED and reflecting surfaces.
import Foundation
import ImageIO
import CoreGraphics

func fail(_ message: String) -> Never {
    FileHandle.standardError.write(Data((message + "\n").utf8))
    exit(1)
}

let args = CommandLine.arguments
guard args.count >= 7, let x = Int(args[1]), let y = Int(args[2]),
      let width = Int(args[3]), let height = Int(args[4]),
      x >= 0, y >= 0, width > 0, height > 0 else {
    fail("用法：check-keylight x y 宽 高 基准.png 对照.png […]")
}
let roi = CGRect(x: x, y: y, width: width, height: height)
var originalSize: CGSize?
print("样本\t平均亮度\tP95\tP99\tP99.9")
for path in args.dropFirst(5) {
    let url = URL(fileURLWithPath: path)
    guard let source = CGImageSourceCreateWithURL(url as CFURL, nil),
          let image = CGImageSourceCreateImageAtIndex(source, 0, nil) else {
        fail("无法读取 \(url.lastPathComponent)")
    }
    let size = CGSize(width: image.width, height: image.height)
    if let previous = originalSize, size != previous { fail("样本尺寸不一致") }
    originalSize = size
    guard CGRect(origin: .zero, size: size).contains(roi),
          let crop = image.cropping(to: roi),
          let rgb = CGColorSpace(name: CGColorSpace.sRGB),
          let context = CGContext(data: nil, width: width, height: height, bitsPerComponent: 8,
                                  bytesPerRow: width * 4, space: rgb,
                                  bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue),
          let data = context.data else { fail("检查取样范围和图片尺寸") }
    context.draw(crop, in: CGRect(origin: .zero, size: roi.size))
    let pixels = data.assumingMemoryBound(to: UInt8.self)
    let count = width * height
    var hist = [Int](repeating: 0, count: 256)
    var total = 0
    for i in stride(from: 0, to: 4 * count, by: 4) {
        let level = (54 * Int(pixels[i]) + 183 * Int(pixels[i + 1]) + 19 * Int(pixels[i + 2]) + 128) >> 8
        hist[level] += 1
        total += level
    }
    func percentile(_ permille: Int) -> Int {
        var sum = 0
        for i in hist.indices {
            sum += hist[i]
            if sum * 1000 >= count * permille { return i }
        }
        return 255
    }
    let mean = String(format: "%.2f", Double(total) / Double(count))
    print("\(url.lastPathComponent)\t\(mean)\t\(percentile(950))\t\(percentile(990))\t\(percentile(999))")
}
