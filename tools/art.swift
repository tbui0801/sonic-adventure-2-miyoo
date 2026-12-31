// art.swift: the app's icon and its picture for Ports (art/*.png), drawn here in flat colours; nothing of the game's own art. Runs on a Mac: swift tools/art.swift
import AppKit
func color(_ hex: Int) -> CGColor { CGColor(srgbRed: CGFloat(hex >> 16) / 255, green: CGFloat(hex >> 8 & 255) / 255, blue: CGFloat(hex & 255) / 255, alpha: 1) }
let blue = color(0x1F5FE0), red = color(0xE8432E), white = color(0xFFFFFF), navy = color(0x101B3B)
func picture(_ file: String, _ w: Int, _ h: Int, _ draw: (CGContext) -> Void) {
    let c = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: 0, space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    draw(c)
    try! NSBitmapImageRep(cgImage: c.makeImage()!).representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: file))
}
func outline(_ s: String, _ size: CGFloat, _ weight: NSFont.Weight, _ spacing: CGFloat = 0) -> CGPath {
    let line = CTLineCreateWithAttributedString(NSAttributedString(string: s, attributes: [.font: NSFont.systemFont(ofSize: size, weight: weight), .kern: spacing]))
    let path = CGMutablePath()
    for run in CTLineGetGlyphRuns(line) as! [CTRun] {
        let n = CTRunGetGlyphCount(run); var g = [CGGlyph](repeating: 0, count: n), p = [CGPoint](repeating: .zero, count: n)
        CTRunGetGlyphs(run, CFRange(), &g); CTRunGetPositions(run, CFRange(), &p)
        let font = (CTRunGetAttributes(run) as NSDictionary)[kCTFontAttributeName] as! CTFont
        for i in 0..<n { if let q = CTFontCreatePathForGlyph(font, g[i], nil) { path.addPath(q, transform: CGAffineTransform(translationX: p[i].x, y: p[i].y)) } }
    }
    return path
}
// middled on a point, leaning right, as wide as asked
func placed(_ path: CGPath, x: CGFloat, y: CGFloat, width: CGFloat, lean: CGFloat) -> CGPath {
    var skew = CGAffineTransform(a: 1, b: 0, c: lean, d: 1, tx: 0, ty: 0)
    let q = path.copy(using: &skew)!, box = q.boundingBoxOfPath, k = width / box.width
    var place = CGAffineTransform(translationX: x, y: y).scaledBy(x: k, y: k).translatedBy(x: -box.midX, y: -box.midY)
    return q.copy(using: &place)!
}
func put(_ c: CGContext, _ path: CGPath, x: CGFloat, y: CGFloat, width: CGFloat, lean: CGFloat) { c.addPath(placed(path, x: x, y: y, width: width, lean: lean)); c.fillPath() }
// blue over red for the two stories, a white wave between, and the 2
func emblem(_ c: CGContext, x: CGFloat, y: CGFloat, r: CGFloat) {
    let two = placed(outline("2", 100, .black), x: x, y: y, width: r * 0.98, lean: 0.16)
    ground(c, x: x, y: y, r: r, wavy: true)
    c.saveGState() // no wave close to the 2
    c.addPath(two.copy(strokingWithWidth: r * 0.2, lineCap: .round, lineJoin: .round, miterLimit: 1)); c.clip()
    ground(c, x: x, y: y, r: r, wavy: false)
    c.restoreGState()
    c.setFillColor(white); c.addPath(two); c.fillPath()
}
func ground(_ c: CGContext, x: CGFloat, y: CGFloat, r: CGFloat, wavy: Bool) {
    c.saveGState()
    c.translateBy(x: x, y: y); c.scaleBy(x: r, y: r)
    c.addEllipse(in: CGRect(x: -1, y: -1, width: 2, height: 2)); c.clip()
    c.setFillColor(blue); c.fill(CGRect(x: -1, y: -1, width: 2, height: 2))
    let wave = CGMutablePath()
    wave.move(to: CGPoint(x: -1.1, y: -0.35)); wave.addCurve(to: CGPoint(x: 1.1, y: 0.35), control1: CGPoint(x: -0.3, y: 0.55), control2: CGPoint(x: 0.3, y: -0.55))
    let low = wave.mutableCopy()!
    low.addLine(to: CGPoint(x: 1.1, y: -1.1)); low.addLine(to: CGPoint(x: -1.1, y: -1.1)); low.closeSubpath()
    c.setFillColor(red); c.addPath(low); c.fillPath()
    if wavy { c.setStrokeColor(white); c.setLineWidth(0.09); c.addPath(wave); c.strokePath() }
    c.restoreGState()
}
picture("art/icon.png", 74, 74) { emblem($0, x: 37, y: 37, r: 35) }
picture("art/ports.png", 250, 340) { c in
    c.addPath(CGPath(roundedRect: CGRect(x: 0, y: 0, width: 250, height: 340), cornerWidth: 12, cornerHeight: 12, transform: nil)); c.clip()
    c.setFillColor(navy); c.fill(CGRect(x: 0, y: 0, width: 250, height: 340))
    emblem(c, x: 125, y: 206, r: 88)
    c.setFillColor(white)
    put(c, outline("SONIC", 60, .black, 2), x: 125, y: 76, width: 150, lean: 0.16)
    put(c, outline("ADVENTURE", 60, .bold, 8), x: 125, y: 40, width: 150, lean: 0.16)
}
