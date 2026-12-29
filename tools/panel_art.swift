// panel_art.swift OUT.raw: the words and figures of the Chao panel (port/chao_panel.c), white with a black edge, 256x128 RGBA. Runs on a Mac: swift tools/panel_art.swift
import AppKit
let W = 256, H = 128, S = 4
let space = CGColorSpaceCreateDeviceRGB()
let c = CGContext(data: nil, width: W * S, height: H * S, bitsPerComponent: 8, bytesPerRow: W * S * 4, space: space, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
c.scaleBy(x: CGFloat(S), y: CGFloat(S))
func put(_ s: String, _ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat, _ size: CGFloat, center: Bool = false) {
    let font = NSFont(name: "ArialRoundedMTBold", size: size)!
    let line = CTLineCreateWithAttributedString(NSAttributedString(string: s, attributes: [.font: font, .foregroundColor: NSColor.white]))
    let run = (CTLineGetGlyphRuns(line) as! [CTRun])[0]
    let n = CTRunGetGlyphCount(run)
    var g = [CGGlyph](repeating: 0, count: n), p = [CGPoint](repeating: .zero, count: n)
    CTRunGetGlyphs(run, CFRange(), &g); CTRunGetPositions(run, CFRange(), &p)
    let width = CGFloat(CTLineGetTypographicBounds(line, nil, nil, nil))
    let left = center ? x + (w - width) / 2 : x + 2.5
    let base = CGFloat(H) - y - h * 0.76
    let path = CGMutablePath()
    for i in 0..<n { if let q = CTFontCreatePathForGlyph(font, g[i], nil) { path.addPath(q, transform: CGAffineTransform(translationX: left + p[i].x, y: base)) } }
    if left + width > x + w - 1 { print("\(s) is too wide: \(width) in \(w)") }
    c.setLineJoin(.round)
    c.addPath(path); c.setStrokeColor(CGColor(red: 0, green: 0, blue: 0, alpha: 1)); c.setLineWidth(4); c.strokePath()
    c.addPath(path); c.setFillColor(CGColor(red: 1, green: 1, blue: 1, alpha: 1)); c.fillPath()
    c.addPath(path); c.setStrokeColor(CGColor(red: 1, green: 1, blue: 1, alpha: 1)); c.setLineWidth(0.5); c.strokePath()
}
put("Swim", 0, 0, 64, 24, 20); put("Fly", 64, 0, 40, 24, 20); put("Run", 104, 0, 48, 24, 20); put("Power", 152, 0, 76, 24, 20)
put("Stamina", 0, 24, 88, 24, 20); put("Lv.", 88, 24, 32, 24, 18); put("LEVEL UP!", 120, 24, 128, 24, 21)
for i in 0..<10 { put(String(i), CGFloat(i * 18), 48, 18, 24, 19, center: true) }
// the frame's corner: what is inside it, and its line
let r: CGFloat = 12
func corner(_ x: CGFloat, _ line: Bool) {
    c.saveGState(); c.clip(to: CGRect(x: x, y: CGFloat(H) - 80 - r, width: r, height: r))
    let box = CGRect(x: x, y: CGFloat(H) - 80 - 4 * r, width: 4 * r, height: 4 * r)
    c.setFillColor(CGColor(red: 1, green: 1, blue: 1, alpha: 1)); c.setStrokeColor(CGColor(red: 1, green: 1, blue: 1, alpha: 1)); c.setLineWidth(2)
    c.addPath(CGPath(roundedRect: line ? box.insetBy(dx: 1, dy: 1) : box, cornerWidth: line ? r - 1 : r, cornerHeight: line ? r - 1 : r, transform: nil))
    if line { c.strokePath() } else { c.fillPath() }
    c.restoreGState()
}
corner(0, false); corner(16, true)
let small = CGContext(data: nil, width: W, height: H, bitsPerComponent: 8, bytesPerRow: W * 4, space: space, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
small.interpolationQuality = .high
small.draw(c.makeImage()!, in: CGRect(x: 0, y: 0, width: W, height: H))
let out = CommandLine.arguments[1]
try! Data(bytes: small.data!, count: W * H * 4).write(to: URL(fileURLWithPath: out + ".raw"))
try! NSBitmapImageRep(cgImage: small.makeImage()!).representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: out + ".png"))
