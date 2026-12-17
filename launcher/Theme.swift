// Theme.swift - Aussehen des Launchers: Stein, Bronze, Pergament – im Stil der Spielmenüs um 2001.
// Nur Darstellung. Farben, Schriften, Fasen (Bevel) und die prozedurale Steinkörnung; keine Bilder aus dem Spiel.
// Kontrast: text/dim/faint auf panel und bg liegen bei mindestens 4.5:1 (WCAG AA).
import SwiftUI
import AppKit

enum Retro {
    // Stein
    static let bg = Color(hex: 0x1D1813), side = Color(hex: 0x15110D)
    static let panelHi = Color(hex: 0x30281F), panelLo = Color(hex: 0x241D17)
    static let bevelHi = Color(hex: 0x6B5A45), bevelLo = Color(hex: 0x0A0806), edge = Color(hex: 0x060504)
    static let well = Color(hex: 0x16120E)
    // Schrift
    static let text = Color(hex: 0xF0E6CF), dim = Color(hex: 0xC4B597), faint = Color(hex: 0xA09276)
    // Bronze
    static let bronze = Color(hex: 0xD9A85B), bronzeHi = Color(hex: 0xF2D394), bronzeMid = Color(hex: 0xC08A45)
    static let bronzeLo = Color(hex: 0x8A5A28), bronzeDark = Color(hex: 0x3A2410), ink = Color(hex: 0x23160A)
    // Zustände
    static let green = Color(hex: 0x9CC77A), red = Color(hex: 0xD9694E), redLo = Color(hex: 0x8E3324), amber = Color(hex: 0xE8B84E)
    static let patina = Color(hex: 0x3F7E79), patinaLo = Color(hex: 0x1D4743)

    static func serif(_ size: CGFloat, bold: Bool = true) -> Font { .custom(bold ? "Copperplate-Bold" : "Copperplate", size: size) }
    static func book(_ size: CGFloat) -> Font { .custom("Palatino-Italic", size: size) }
    static let gold = LinearGradient(colors: [bronzeHi, bronze, bronzeMid], startPoint: .top, endPoint: .bottom)
}

/// Prozedurale Steinkörnung: kleine helle/dunkle Quadrate, feste Saat (sieht bei jedem Start gleich aus).
struct Grain: View {
    var seed: UInt64 = 2001
    var density: Double = 380     // Fläche (pt²) pro Korn
    var body: some View {
        Canvas { ctx, size in
            var s = seed
            func rnd() -> Double { s = s &* 6364136223846793005 &+ 1442695040888963407; return Double(s >> 11) / Double(1 << 53) }
            let n = Int(size.width * size.height / density)
            for _ in 0..<n {
                let x = rnd() * size.width, y = rnd() * size.height
                let k = rnd() < 0.7 ? 1.0 : 2.0
                let light = rnd() < 0.45
                ctx.fill(Path(CGRect(x: x.rounded(), y: y.rounded(), width: k, height: k)),
                         with: .color((light ? Color(hex: 0xFFF3DC) : .black).opacity(0.05 + rnd() * 0.08)))
            }
        }
        .allowsHitTesting(false).accessibilityHidden(true)
    }
}

/// Fase: oben/links hell, unten/rechts dunkel (raised) bzw. umgekehrt (sunken).
struct Bevel: View {
    var raised = true
    var width: CGFloat = 1.5
    var hi: Color = Retro.bevelHi, lo: Color = Retro.bevelLo
    var radius: CGFloat = 3
    var body: some View {
        RoundedRectangle(cornerRadius: radius)
            .strokeBorder(LinearGradient(colors: raised ? [hi, hi.opacity(0.4), lo.opacity(0.7), lo] : [lo, lo.opacity(0.7), hi.opacity(0.4), hi],
                                         startPoint: .topLeading, endPoint: .bottomTrailing), lineWidth: width)
            .allowsHitTesting(false)
    }
}

/// Erhabene Steinplatte mit Fase und dunkler Außenkante
struct Plate: ViewModifier {
    var raised = true
    var fill: AnyShapeStyle = AnyShapeStyle(LinearGradient(colors: [Retro.panelHi, Retro.panelLo], startPoint: .top, endPoint: .bottom))
    func body(content: Content) -> some View {
        content
            .background(RoundedRectangle(cornerRadius: 4).fill(fill))
            .overlay(Bevel(raised: raised, width: 2, radius: 4).padding(1))
            .overlay(RoundedRectangle(cornerRadius: 4).strokeBorder(Retro.edge, lineWidth: 1))
    }
}
extension View {
    func plate(raised: Bool = true) -> some View { modifier(Plate(raised: raised)) }
    func sunken() -> some View {
        modifier(Plate(raised: false, fill: AnyShapeStyle(Retro.well)))
    }
    /// gravierte Schrift: dunkler Schatten nach unten
    func engraved() -> some View { shadow(color: .black.opacity(0.85), radius: 0, x: 0, y: 1.5) }
}

/// Raute (Zierelement)
struct Diamond: Shape {
    func path(in r: CGRect) -> Path {
        Path { p in p.move(to: CGPoint(x: r.midX, y: r.minY)); p.addLine(to: CGPoint(x: r.maxX, y: r.midY))
            p.addLine(to: CGPoint(x: r.midX, y: r.maxY)); p.addLine(to: CGPoint(x: r.minX, y: r.midY)); p.closeSubpath() }
    }
}

/// Zierlinie: Linie – Raute – Linie, graviert
struct Ornament: View {
    var width: CGFloat? = nil
    var body: some View {
        HStack(spacing: 6) {
            rule(LinearGradient(colors: [Retro.bronze.opacity(0), Retro.bronze], startPoint: .leading, endPoint: .trailing))
            Diamond().fill(Retro.bronze).overlay(Diamond().stroke(Retro.bronzeDark, lineWidth: 1)).frame(width: 12, height: 8)
            rule(LinearGradient(colors: [Retro.bronze, Retro.bronze.opacity(0)], startPoint: .leading, endPoint: .trailing))
        }
        .frame(width: width, height: 10).accessibilityHidden(true)
    }
    func rule(_ g: LinearGradient) -> some View {
        VStack(spacing: 0) { Rectangle().fill(g).frame(height: 1.5); Rectangle().fill(.black.opacity(0.6)).frame(height: 1) }
    }
}

/// Bronze-Knopf mit Fase (Hauptaktion)
struct BronzeButton: ButtonStyle {
    var danger = false
    var big = false
    @Environment(\.isEnabled) private var enabled
    func makeBody(configuration c: Configuration) -> some View {
        let down = c.isPressed
        let top = danger ? Retro.red : Retro.bronzeHi, mid = danger ? Color(hex: 0xB04A34) : Retro.bronzeMid, bot = danger ? Retro.redLo : Retro.bronzeLo
        return c.label
            .font(Retro.serif(big ? 16 : 13))
            .tracking(1)
            .foregroundColor(danger ? Retro.text : Retro.ink)
            .shadow(color: danger ? .black.opacity(0.6) : Retro.bronzeHi.opacity(0.6), radius: 0, x: 0, y: danger ? -1 : 1)
            .padding(.horizontal, big ? 30 : 16).padding(.vertical, big ? 10 : 7)
            .background(RoundedRectangle(cornerRadius: 3).fill(LinearGradient(colors: down ? [bot, mid, top] : [top, mid, bot], startPoint: .top, endPoint: .bottom)))
            .overlay(Bevel(raised: !down, width: 1.5, hi: Color.white.opacity(0.55), lo: Color.black.opacity(0.55), radius: 3).padding(1))
            .overlay(RoundedRectangle(cornerRadius: 3).strokeBorder(Retro.bronzeDark, lineWidth: 1))
            .offset(y: down ? 1 : 0)
            .saturation(enabled ? 1 : 0.15).opacity(enabled ? 1 : 0.5)
            .contentShape(Rectangle())
    }
}

/// Steinknopf mit Fase (Nebenaktion)
struct StoneButton: ButtonStyle {
    @Environment(\.isEnabled) private var enabled
    func makeBody(configuration c: Configuration) -> some View {
        let down = c.isPressed
        return c.label
            .font(.system(size: 12.5, weight: .medium))
            .foregroundColor(Retro.text)
            .padding(.horizontal, 12).padding(.vertical, 5)
            .background(RoundedRectangle(cornerRadius: 3).fill(LinearGradient(colors: down ? [Color(hex: 0x2A231C), Color(hex: 0x3D3227)] : [Color(hex: 0x4A3D30), Color(hex: 0x2F271F)],
                                                                               startPoint: .top, endPoint: .bottom)))
            .overlay(Bevel(raised: !down, width: 1.5, hi: Color(hex: 0x8C7A62), lo: .black, radius: 3).padding(0.5))
            .overlay(RoundedRectangle(cornerRadius: 3).strokeBorder(Retro.edge, lineWidth: 1))
            .offset(y: down ? 1 : 0)
            .opacity(enabled ? 1 : 0.45)
            .contentShape(Rectangle())
    }
}

/// Medaillon: Bronzering mit Patina-Feld und Symbol (für die Spielkacheln)
struct Medallion: View {
    let symbol: String
    var size: CGFloat = 76
    var body: some View {
        ZStack {
            Circle().fill(.black.opacity(0.45)).offset(x: 1.5, y: 3)
            Circle().fill(LinearGradient(colors: [Retro.bronzeHi, Retro.bronzeMid, Retro.bronzeLo], startPoint: .top, endPoint: .bottom))
            Circle().strokeBorder(Retro.bronzeDark, lineWidth: 1.5)
            Circle().fill(LinearGradient(colors: [Retro.patina, Retro.patinaLo], startPoint: .top, endPoint: .bottom)).padding(size * 0.11)
            Circle().strokeBorder(LinearGradient(colors: [.black.opacity(0.7), Retro.bronzeHi.opacity(0.6)], startPoint: .top, endPoint: .bottom), lineWidth: 2).padding(size * 0.11)
            Image(systemName: symbol).font(.system(size: size * 0.38, weight: .semibold)).foregroundColor(Retro.text).engraved()
        }
        .frame(width: size, height: size).accessibilityHidden(true)
    }
}

/// Umschalter im Stil der Zeit: Reihe aus Steinknöpfen, der gewählte ist eingedrückt und bronzen beschriftet.
struct Segmented<T: Hashable>: View {
    @Binding var selection: T
    let options: [(T, String)]
    var body: some View {
        HStack(spacing: 0) {
            ForEach(options.indices, id: \.self) { i in
                let (value, label) = options[i]
                let on = value == selection
                Button { selection = value } label: {
                    Text(label).font(.system(size: 12.5, weight: on ? .semibold : .regular))
                        .foregroundColor(on ? Retro.bronzeHi : Retro.text)
                        .padding(.horizontal, 14).padding(.vertical, 6)
                        .frame(minWidth: 84)
                        .background(Rectangle().fill(on ? AnyShapeStyle(Retro.well)
                                                        : AnyShapeStyle(LinearGradient(colors: [Color(hex: 0x4A3D30), Color(hex: 0x2F271F)], startPoint: .top, endPoint: .bottom))))
                        .overlay(Bevel(raised: !on, width: 1.5, hi: Color(hex: 0x8C7A62), lo: .black, radius: 0))
                        .overlay(alignment: .bottom) { if on { Rectangle().fill(Retro.bronze).frame(height: 2).padding(.horizontal, 6).padding(.bottom, 3) } }
                        .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .accessibilityAddTraits(on ? [.isSelected] : [])
                if i < options.count - 1 { Rectangle().fill(Retro.edge).frame(width: 1) }
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: 3))
        .overlay(RoundedRectangle(cornerRadius: 3).strokeBorder(Retro.edge, lineWidth: 1))
        .fixedSize()
    }
}

/// Verweis im Stil der Seite: bronzen, unterstrichen
struct InkLink: ButtonStyle {
    func makeBody(configuration c: Configuration) -> some View {
        c.label.font(.system(size: 13)).underline().foregroundColor(c.isPressed ? Retro.bronze : Retro.bronzeHi)
            .onHover { inside in if inside { NSCursor.pointingHand.push() } else { NSCursor.pop() } }
    }
}
