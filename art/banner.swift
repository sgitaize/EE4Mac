// art/banner.swift <logo.svg> <banner.svg> - GitHub-Banner für EE4Mac als SVG schreiben (1280x320).
// Stil wie das Symbol: Steinfläche mit Körnung, Fase, Bronze-Zierlinien, gravierte Serifen-Schrift.
// Schrift wird mit CoreText in Pfade umgewandelt, damit das SVG überall gleich aussieht (keine Schriftdatei nötig).
// Das Symbol wird aus art/logo.svg eingebettet. PNG: art/render.swift (siehe art/make_art.sh).
import AppKit
import CoreText

let a = CommandLine.arguments
guard a.count == 3, let logoSrc = try? String(contentsOfFile: a[1], encoding: .utf8) else {
    FileHandle.standardError.write(Data("Aufruf: banner <logo.svg> <banner.svg>\n".utf8)); exit(2)
}
let W = 1280.0, H = 320.0
func f(_ x: Double) -> String { String(format: "%.2f", x).replacingOccurrences(of: #"\.?0+$"#, with: "", options: .regularExpression) }

/// Text als SVG-Pfad (Grundlinie bei y, links bei x); liefert Pfad und Breite.
func textPath(_ s: String, font name: String, size: Double, x: Double, y: Double, kern: Double = 0) -> (String, Double) {
    let font = CTFontCreateWithName(name as CFString, size, nil)
    let attr = NSAttributedString(string: s, attributes: [.font: font, .kern: kern])
    let line = CTLineCreateWithAttributedString(attr)
    var d = ""
    for run in CTLineGetGlyphRuns(line) as! [CTRun] {
        let n = CTRunGetGlyphCount(run)
        var glyphs = [CGGlyph](repeating: 0, count: n), pos = [CGPoint](repeating: .zero, count: n)
        CTRunGetGlyphs(run, CFRange(location: 0, length: n), &glyphs)
        CTRunGetPositions(run, CFRange(location: 0, length: n), &pos)
        let rf = (CTRunGetAttributes(run) as NSDictionary)[kCTFontAttributeName] as! CTFont
        for i in 0..<n {
            guard let p = CTFontCreatePathForGlyph(rf, glyphs[i], nil) else { continue }
            let ox = x + pos[i].x, oy = y
            p.applyWithBlock { e in
                let pt = e.pointee.points
                func P(_ k: Int) -> String { "\(f(ox + pt[k].x)) \(f(oy - pt[k].y))" }
                switch e.pointee.type {
                case .moveToPoint: d += "M\(P(0))"
                case .addLineToPoint: d += "L\(P(0))"
                case .addQuadCurveToPoint: d += "Q\(P(0)) \(P(1))"
                case .addCurveToPoint: d += "C\(P(0)) \(P(1)) \(P(2))"
                case .closeSubpath: d += "Z"
                @unknown default: break
                }
            }
        }
    }
    return (d, CTLineGetTypographicBounds(line, nil, nil, nil))
}

var o: [String] = []
o.append(##"<svg xmlns="http://www.w3.org/2000/svg" width="1280" height="320" viewBox="0 0 1280 320">"##)
o.append("<!-- EE4Mac GitHub-Banner: erzeugt von art/banner.swift aus art/logo.svg. Eigene Zeichnung, keine Spielgrafik. -->")
o.append("""
<defs>
  <linearGradient id="bStone" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#3B3129"/><stop offset="1" stop-color="#211A15"/></linearGradient>
  <linearGradient id="bEdge" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#8C7A62"/><stop offset="0.5" stop-color="#4A3E31"/><stop offset="1" stop-color="#120E0A"/></linearGradient>
  <linearGradient id="bGold" x1="0" y1="96" x2="0" y2="182" gradientUnits="userSpaceOnUse"><stop offset="0" stop-color="#F4D9A0"/><stop offset="0.5" stop-color="#E0B26A"/><stop offset="1" stop-color="#A8743A"/></linearGradient>
  <clipPath id="bDeco"><rect x="29" y="29" width="1222" height="262"/></clipPath>
  <clipPath id="bInner"><rect x="14" y="14" width="1252" height="292"/></clipPath>
</defs>
""")
// Fläche mit Fase
o.append(##"<rect x="0" y="0" width="1280" height="320" fill="url(#bEdge)"/>"##)
o.append(##"<rect x="14" y="14" width="1252" height="292" fill="url(#bStone)"/>"##)
// Körnung
struct LCG: RandomNumberGenerator { var s: UInt64; mutating func next() -> UInt64 { s = s &* 6364136223846793005 &+ 1442695040888963407; return s } }
var g = LCG(s: 2001)
o.append(##"<g clip-path="url(#bInner)">"##)
for _ in 0..<1400 {
    let x = Double.random(in: 14...1266, using: &g), y = Double.random(in: 14...306, using: &g)
    let s = [2.0, 2, 3, 4].randomElement(using: &g)!, light = Double.random(in: 0...1, using: &g) < 0.45
    o.append(##"<rect x="\##(f(x))" y="\##(f(y))" width="\##(f(s))" height="\##(f(s))" fill="\##(light ? "#FFF3DC" : "#000")" opacity="\##(String(format: "%.2f", Double.random(in: 0.04...0.11, using: &g)))"/>"##)
}
o.append("</g>")
// rechts: eingraviertes Gradnetz einer großen Kugel, angeschnitten (sehr dezent)
do {
    let cx = 1130.0, cy = 160.0, r = 250.0
    o.append(##"<g clip-path="url(#bDeco)"><g fill="none" stroke-width="2" transform="rotate(-18 \##(f(cx)) \##(f(cy)))">"##)
    for (col, op, dy) in [("#000", 0.35, 1.5), ("#E0B26A", 0.13, 0.0)] {
        o.append(##"<g stroke="\##(col)" stroke-opacity="\##(op)" transform="translate(0 \##(f(dy)))">"##)
        o.append(##"<circle cx="\##(f(cx))" cy="\##(f(cy))" r="\##(f(r))"/>"##)
        for d in [0.0, 35, 65] {
            if d == 0 { o.append(##"<line x1="\##(f(cx))" y1="\##(f(cy - r))" x2="\##(f(cx))" y2="\##(f(cy + r))"/>"##) }
            else { o.append(##"<ellipse cx="\##(f(cx))" cy="\##(f(cy))" rx="\##(f(r * cos(d * .pi / 180)))" ry="\##(f(r))"/>"##) }
        }
        for d in [-50.0, -25, 0, 25, 50] {
            let y = cy + r * sin(d * .pi / 180), hw = r * cos(d * .pi / 180)
            o.append(##"<line x1="\##(f(cx - hw))" y1="\##(f(y))" x2="\##(f(cx + hw))" y2="\##(f(y))"/>"##)
        }
        o.append("</g>")
    }
    o.append("</g></g>")
}
// doppelte Zierlinie innen (graviert: dunkel, hell versetzt) + Bronze-Ecken
for (inset, col, op) in [(26.0, "#000", 0.5), (27.5, "#F3DDB0", 0.14)] {
    o.append(##"<rect x="\##(inset)" y="\##(inset)" width="\##(f(W - 2 * inset))" height="\##(f(H - 2 * inset))" fill="none" stroke="\##(col)" stroke-opacity="\##(op)" stroke-width="2"/>"##)
}
for (cx, cy) in [(27.0, 27.0), (W - 27, 27), (27, H - 27), (W - 27, H - 27)] {
    let s = 7.0
    o.append(##"<polygon points="\##(f(cx)),\##(f(cy - s)) \##(f(cx + s)),\##(f(cy)) \##(f(cx)),\##(f(cy + s)) \##(f(cx - s)),\##(f(cy))" fill="#C99A55" stroke="#3A2410" stroke-width="1.5"/>"##)
}
// Symbol einbetten (IDs umbenennen, damit sie nicht kollidieren)
var body = logoSrc
if let r = body.range(of: "<svg[^>]*>", options: .regularExpression) { body.removeSubrange(body.startIndex..<r.upperBound) }
body = body.replacingOccurrences(of: "</svg>", with: "")
body = body.replacingOccurrences(of: #"id="(\w+)""#, with: #"id="L$1""#, options: .regularExpression)
body = body.replacingOccurrences(of: #"url\(#(\w+)\)"#, with: "url(#L$1)", options: .regularExpression)
let logoSize = 272.0, lx = 44.0, ly = (H - logoSize) / 2
o.append(##"<g transform="translate(\##(f(lx)) \##(f(ly))) scale(\##(f(logoSize / 1024)))">"##)
o.append(body)
o.append("</g>")

// Schrift
let tx = 330.0
let (title, tw) = textPath("EE4Mac", font: "Copperplate-Bold", size: 112, x: tx, y: 178, kern: 4)
o.append(##"<path d="\##(title)" fill="#000" opacity="0.6" transform="translate(2 4)"/>"##)
o.append(##"<path d="\##(title)" fill="#FFF1CC" opacity="0.5" transform="translate(-1 -1.5)"/>"##)
o.append(##"<path d="\##(title)" fill="url(#bGold)" stroke="#3A2410" stroke-width="1.5"/>"##)
// Zierlinie: Linie – Raute – Linie
let ry = 206.0, rw = max(tw, 560)
o.append(##"<line x1="\##(f(tx))" y1="\##(f(ry + 1.5))" x2="\##(f(tx + rw))" y2="\##(f(ry + 1.5))" stroke="#000" stroke-opacity="0.5" stroke-width="2"/>"##)
o.append(##"<line x1="\##(f(tx))" y1="\##(f(ry))" x2="\##(f(tx + rw))" y2="\##(f(ry))" stroke="#C99A55" stroke-width="2"/>"##)
let dx = tx + rw / 2
o.append(##"<polygon points="\##(f(dx)),\##(f(ry - 8)) \##(f(dx + 12)),\##(f(ry)) \##(f(dx)),\##(f(ry + 8)) \##(f(dx - 12)),\##(f(ry))" fill="#C99A55" stroke="#3A2410" stroke-width="1.5"/>"##)
let (sub, _) = textPath("EMPIRE EARTH FOR MAC", font: "Copperplate", size: 30, x: tx + 2, y: 250, kern: 5)
o.append(##"<path d="\##(sub)" fill="#000" opacity="0.55" transform="translate(1 2)"/>"##)
o.append(##"<path d="\##(sub)" fill="#E8DCC0"/>"##)
let (tag, _) = textPath("Grundspiel & Zeitalter der Eroberungen · nativ auf Apple Silicon", font: "Palatino-Italic", size: 21, x: tx + 2, y: 280)
o.append(##"<path d="\##(tag)" fill="#B8A684"/>"##)
o.append("</svg>")
try! (o.joined(separator: "\n") + "\n").write(toFile: a[2], atomically: true, encoding: .utf8)
print(a[2])
