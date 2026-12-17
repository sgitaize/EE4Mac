// art/render.swift <svg> <png> <breite> [höhe] - SVG mit macOS-Bordmitteln (NSImage/CoreSVG) als PNG rendern.
// Benutzt von art/make_art.sh; kein Homebrew nötig.
import AppKit
let a = CommandLine.arguments
guard a.count >= 4, let w = Int(a[3]), let img = NSImage(contentsOf: URL(fileURLWithPath: a[1])) else {
    FileHandle.standardError.write(Data("usage: render <svg> <png> <breite> [höhe]\n".utf8)); exit(2)
}
let h = a.count > 4 ? Int(a[4]) ?? w : w
let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: w, pixelsHigh: h, bitsPerSample: 8, samplesPerPixel: 4,
                           hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
rep.size = NSSize(width: w, height: h)
NSGraphicsContext.saveGraphicsState()
NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)
NSGraphicsContext.current?.imageInterpolation = .high
img.draw(in: NSRect(x: 0, y: 0, width: w, height: h))
NSGraphicsContext.restoreGraphicsState()
guard let png = rep.representation(using: .png, properties: [:]) else { exit(3) }
do { try png.write(to: URL(fileURLWithPath: a[2])) } catch { exit(4) }
