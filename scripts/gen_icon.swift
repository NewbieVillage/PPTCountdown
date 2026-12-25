import AppKit
import Foundation

func generate(size: Int, out: URL) {
    let s = CGFloat(size) / 1024.0
    let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: size, pixelsHigh: size,
                               bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true,
                               isPlanar: false, colorSpaceName: .deviceRGB,
                               bytesPerRow: 0, bitsPerPixel: 0)!
    // 设计坐标以左上角为原点，转换为 NSBitmapImageRep 的左下原点
    func R(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat) -> NSRect {
        NSRect(x: x*s, y: CGFloat(size) - (y + h)*s, width: w*s, height: h*s)
    }
    func P(_ x: CGFloat, _ y: CGFloat) -> NSPoint {
        NSPoint(x: x*s, y: CGFloat(size) - y*s)
    }
    func rr(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat, _ r: CGFloat) -> NSBezierPath {
        NSBezierPath(roundedRect: R(x, y, w, h), xRadius: r*s, yRadius: r*s)
    }

    NSGraphicsContext.saveGraphicsState()
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)
    let ctx = NSGraphicsContext.current!.cgContext
    ctx.setAllowsAntialiasing(true)
    ctx.interpolationQuality = .high

    let bg = NSGradient(starting: NSColor(calibratedRed: 0.13, green: 0.22, blue: 0.17, alpha: 1),
                        ending: NSColor(calibratedRed: 0.05, green: 0.10, blue: 0.07, alpha: 1))!
    let bgPath = rr(32, 32, 960, 960, 224)
    bg.draw(in: bgPath, angle: -90)
    NSColor(calibratedRed: 0.20, green: 0.36, blue: 0.26, alpha: 1).setStroke()
    bgPath.lineWidth = 8*s
    bgPath.stroke()

    let green = NSColor(calibratedRed: 0.22, green: 0.98, blue: 0.45, alpha: 1)
    let dim = NSColor(calibratedRed: 0.22, green: 0.98, blue: 0.45, alpha: 0.45)

    func centeredText(_ text: String, font: NSFont, color: NSColor, centerY: CGFloat) {
        let p = NSMutableParagraphStyle(); p.alignment = .center
        let attrs: [NSAttributedString.Key: Any] = [
            .font: font, .foregroundColor: color, .paragraphStyle: p
        ]
        let str = NSAttributedString(string: text, attributes: attrs)
        let th = str.size().height
        let box = R(0, centerY - th/(2*s) - 5, 1024, th/s + 10)
        str.draw(in: box)
    }

    if size <= 48 {
        centeredText("08", font: NSFont.boldSystemFont(ofSize: 560*s), color: green, centerY: 440)
        let aw: CGFloat = 150
        let p = NSBezierPath()
        p.move(to: P(512 - aw/2, 790)); p.line(to: P(512, 880)); p.line(to: P(512 + aw/2, 790))
        p.lineWidth = 46*s; p.lineCapStyle = .round; p.lineJoinStyle = .round
        green.setStroke(); p.stroke()
    } else {
        let card = rr(150, 250, 724, 524, 48)
        NSColor(calibratedRed: 0.03, green: 0.07, blue: 0.05, alpha: 1).setFill()
        card.fill()
        NSColor(calibratedRed: 0.18, green: 0.34, blue: 0.24, alpha: 1).setStroke()
        card.lineWidth = 6*s
        card.stroke()

        centeredText("08", font: NSFont.monospacedDigitSystemFont(ofSize: 400*s, weight: .bold),
                     color: green, centerY: 512)
        NSColor(calibratedRed: 0.01, green: 0.03, blue: 0.02, alpha: 0.95).setFill()
        R(156, 498, 712, 20).fill()
        NSColor(calibratedRed: 0.22, green: 0.98, blue: 0.45, alpha: 0.7).setFill()
        R(156, 496, 712, 3).fill()
        NSColor.black.withAlphaComponent(0.35).setFill()
        R(156, 518, 712, 24).fill()

        centeredText("09", font: NSFont.boldSystemFont(ofSize: 155*s), color: dim, centerY: 168)
        let aw: CGFloat = 110
        let arrow = NSBezierPath()
        arrow.move(to: P(512 - aw/2, 840)); arrow.line(to: P(512, 912)); arrow.line(to: P(512 + aw/2, 840))
        arrow.lineWidth = 28*s; arrow.lineCapStyle = .round; arrow.lineJoinStyle = .round
        green.setStroke(); arrow.stroke()
    }
    NSGraphicsContext.restoreGraphicsState()
    try! rep.representation(using: .png, properties: [:])!.write(to: out)
}

let dest = URL(fileURLWithPath: CommandLine.arguments[1])
try! FileManager.default.createDirectory(at: dest, withIntermediateDirectories: true)
let specs: [(String, Int)] = [
    ("icon_16x16.png", 16), ("icon_16x16@2x.png", 32),
    ("icon_32x32.png", 32), ("icon_32x32@2x.png", 64), ("icon_48x48.png", 48),
    ("icon_128x128.png", 128), ("icon_128x128@2x.png", 256),
    ("icon_256x256.png", 256), ("icon_256x256@2x.png", 512),
    ("icon_512x512.png", 512), ("icon_512x512@2x.png", 1024),
]
for (name, px) in specs { generate(size: px, out: dest.appendingPathComponent(name)) }
print("iconset generated")
