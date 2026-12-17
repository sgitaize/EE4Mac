// Views.swift - Seitenleiste und Seiten: Spielen, Einstellungen, Multiplayer, Info & Updates.
// Aussehen (Stein, Bronze, Fasen, Schriften): Theme.swift.
import SwiftUI
import AppKit

struct Card<C: View>: View {
    var title: String? = nil
    var icon: String? = nil
    @ViewBuilder var content: C
    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            if let t = title {
                VStack(alignment: .leading, spacing: 7) {
                    HStack(spacing: 9) {
                        if let i = icon { Image(systemName: i).font(.system(size: 13, weight: .semibold)).foregroundColor(Retro.bronze).frame(width: 18) }
                        Text(t).font(Retro.serif(15)).tracking(0.8).foregroundStyle(Retro.gold).engraved()
                    }.accessibilityElement(children: .combine).accessibilityAddTraits(.isHeader)
                    Groove()
                }
            }
            content
        }
        .padding(18)
        .frame(maxWidth: .infinity, alignment: .leading)
        .plate()
    }
}
/// eingravierte Trennlinie (dunkel, darunter hell)
struct Groove: View {
    var body: some View {
        VStack(spacing: 0) { Rectangle().fill(.black.opacity(0.7)).frame(height: 1); Rectangle().fill(Retro.bevelHi.opacity(0.45)).frame(height: 1) }
            .accessibilityHidden(true)
    }
}
struct Hint: View {
    let text: String; var color: Color = Retro.dim
    init(_ t: String, color: Color = Retro.dim) { text = t; self.color = color }
    var body: some View { Text(text).font(.system(size: 12)).foregroundColor(color).lineSpacing(1.5).fixedSize(horizontal: false, vertical: true) }
}
struct FormRow<C: View>: View {
    let label: String
    @ViewBuilder var content: C
    var body: some View {
        HStack(alignment: .center, spacing: 12) {
            Text(label).font(.system(size: 13)).foregroundColor(Retro.dim).frame(width: 150, alignment: .leading)
            content.frame(maxWidth: .infinity, alignment: .leading)
        }
    }
}
struct PageHeader: View {
    let title: String, subtitle: String
    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text(title).font(Retro.serif(30)).tracking(1.5).foregroundStyle(Retro.gold).engraved().accessibilityAddTraits(.isHeader)
            Ornament().frame(maxWidth: 360)
            Text(subtitle).font(Retro.book(14.5)).foregroundColor(Retro.dim).fixedSize(horizontal: false, vertical: true)
        }.frame(maxWidth: .infinity, alignment: .leading).padding(.bottom, 2)
    }
}

/// App-Symbol (art/logo.svg, eingebettet in LogoImage.swift); Ersatz: Erdkugel-Medaillon
struct Mark: View {
    var size: CGFloat = 36
    var body: some View {
        Group {
            if let img = LogoImage.image { Image(nsImage: img).resizable().interpolation(.high) }
            else { Medallion(symbol: "globe.europe.africa.fill", size: size) }
        }.frame(width: size, height: size).accessibilityHidden(true)
    }
}

struct NavItem: View {
    let page: Page
    let selected: Bool
    let action: () -> Void
    var body: some View {
        Button(action: action) {
            HStack(spacing: 10) {
                Diamond().fill(selected ? Retro.bronze : .clear).overlay(Diamond().stroke(selected ? Retro.bronzeDark : Retro.faint, lineWidth: 1))
                    .frame(width: 9, height: 12)
                Text(L(page.titleKey)).font(Retro.serif(14)).tracking(0.5)
                    .foregroundStyle(selected ? AnyShapeStyle(Retro.gold) : AnyShapeStyle(Retro.dim)).engraved()
                    .lineLimit(1).minimumScaleFactor(0.8)
                Spacer(minLength: 0)
            }
            .padding(.horizontal, 12).padding(.vertical, 10)
            .background { if selected { Color.clear.plate() } }
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityAddTraits(selected ? .isSelected : [])
    }
}

/// kleines Schild „Beta“ (Vorabversion)
struct BetaTag: View {
    var body: some View {
        Text(L("upd.beta").uppercased()).font(Retro.serif(10)).tracking(1.2).foregroundColor(Retro.panelLo)
            .padding(.horizontal, 6).padding(.vertical, 2)
            .background(RoundedRectangle(cornerRadius: 2).fill(Retro.bronze))
            .accessibilityLabel(L("upd.beta"))
    }
}

/// dezenter Hinweis oben im Inhaltsbereich: neue Version gefunden
struct UpdateBanner: View {
    let version: String
    var beta = false
    let action: () -> Void
    var body: some View {
        HStack(spacing: 10) {
            Image(systemName: "arrow.down.circle.fill").font(.system(size: 14)).foregroundColor(Retro.bronze)
            Text(L("upd.banner", version)).font(Retro.serif(13)).tracking(0.5).foregroundStyle(Retro.gold).engraved()
            if beta { BetaTag() }
            Spacer(minLength: 0)
            Button(L("upd.view"), action: action).buttonStyle(BronzeButton())
        }
        .padding(.horizontal, 28).padding(.vertical, 8)
        .background(Retro.panelLo)
        .overlay(alignment: .bottom) { Rectangle().fill(Retro.bevelLo).frame(height: 1) }
        .accessibilityElement(children: .contain)
    }
}

struct ContentView: View {
    @ObservedObject var m: Model
    @StateObject private var up = UpdateModel()
    var body: some View {
        HStack(spacing: 0) {
            VStack(alignment: .leading, spacing: 6) {
                VStack(spacing: 8) {
                    Mark(size: 84)
                    Text("EE4Mac").font(Retro.serif(22)).tracking(1.5).foregroundStyle(Retro.gold).engraved()
                    Text("Empire Earth for Mac").font(Retro.book(12)).foregroundColor(Retro.dim)
                    Text(Paths.appVersion).font(.system(size: 11, design: .monospaced)).foregroundColor(Retro.faint)
                }
                .frame(maxWidth: .infinity).padding(.top, 22).padding(.bottom, 6)
                Ornament().padding(.horizontal, 4).padding(.bottom, 12)
                ForEach(Page.allCases) { p in NavItem(page: p, selected: m.page == p) { m.page = p } }
                Spacer()
                if m.running != nil {
                    HStack(spacing: 7) {
                        Circle().fill(Retro.green).overlay(Circle().stroke(.black.opacity(0.6), lineWidth: 1)).frame(width: 9, height: 9)
                        Text(L("play.running")).font(.system(size: 12)).foregroundColor(Retro.dim)
                    }.padding(.horizontal, 10).padding(.vertical, 7).frame(maxWidth: .infinity, alignment: .leading).sunken()
                }
            }
            .padding(14).padding(.top, 18).frame(width: 206)
            .background(ZStack { Retro.side; Grain(seed: 7, density: 300) }.ignoresSafeArea())
            // Bronze-Leiste als Trenner
            HStack(spacing: 0) {
                Rectangle().fill(Retro.edge).frame(width: 1)
                Rectangle().fill(LinearGradient(colors: [Retro.bronzeHi, Retro.bronzeMid, Retro.bronzeLo], startPoint: .leading, endPoint: .trailing)).frame(width: 3)
                Rectangle().fill(Retro.edge).frame(width: 1)
            }.ignoresSafeArea().accessibilityHidden(true)
            VStack(spacing: 0) {
            if let v = up.available, m.page != .about {
                UpdateBanner(version: v, beta: up.availableBeta) { m.page = .about }
            }
            ScrollView {
                VStack(alignment: .leading, spacing: 18) {
                    switch m.page {
                    case .play: PlayPage(m: m)
                    case .settings: SettingsPage(m: m)
                    case .mp: MPPage(m: m)
                    case .about: AboutPage(m: m, up: up)
                    }
                }.padding(.horizontal, 28).padding(.top, 16).padding(.bottom, 26).frame(maxWidth: .infinity, alignment: .leading)
            }
            }
            .background(ZStack { Retro.bg; Grain() }.ignoresSafeArea())
        }
        .task { await up.silentCheck(m) }
        .frame(minWidth: 780, minHeight: 560)
        .background(Retro.bg)
        .tint(Retro.bronzeMid)
        .preferredColorScheme(.dark)
    }
}

// MARK: Spielen

struct GameTile: View {
    @ObservedObject var m: Model
    let kind: GameKind
    var body: some View {
        let isRunning = m.running == kind
        VStack(spacing: 14) {
            Medallion(symbol: kind.symbol, size: 78)
            VStack(spacing: 4) {
                Text(L(kind.titleKey)).font(Retro.serif(17)).foregroundStyle(Retro.gold).engraved().multilineTextAlignment(.center)
                    .lineLimit(2).minimumScaleFactor(0.85)
                Text(L(kind.subKey)).font(Retro.book(13)).foregroundColor(Retro.dim)
            }
            Spacer(minLength: 0)
            if isRunning {
                HStack(spacing: 8) {
                    Button(m.stopping ? L("play.kill") : L("play.stop")) { m.stopping ? m.forceQuit() : m.quitGame() }.buttonStyle(BronzeButton(danger: true, big: true))
                }
            } else {
                Button(L("play.start")) { m.launch(kind) }.buttonStyle(BronzeButton(big: true)).disabled(m.running != nil)
            }
        }
        .padding(.horizontal, 20).padding(.vertical, 22).frame(maxWidth: .infinity, maxHeight: .infinity)
        .plate()
        .overlay(RoundedRectangle(cornerRadius: 4).strokeBorder(Retro.green, lineWidth: 2).opacity(isRunning ? 1 : 0))
    }
}

struct PlayPage: View {
    @ObservedObject var m: Model
    var body: some View {
        PageHeader(title: L("play.title"), subtitle: L("play.sub"))
        HStack(spacing: 16) { ForEach(GameKind.allCases) { GameTile(m: m, kind: $0) } }.fixedSize(horizontal: false, vertical: true)
        if !m.stuck.isEmpty {
            Card {
                HStack(alignment: .top, spacing: 10) {
                    Image(systemName: "exclamationmark.triangle.fill").foregroundColor(Retro.amber)
                    VStack(alignment: .leading, spacing: 8) {
                        Hint(L("play.hung", m.stuck.map { String($0.pid) }.joined(separator: ", ")), color: Retro.text)
                        Button(L("play.kill")) { m.killStuck() }.buttonStyle(StoneButton())
                    }
                }
            }
        } else if m.outsideRunning {
            Card { Hint(L("play.otherRunning")) }
        }
        ScreenCard(m: m)
        if !m.status.isEmpty {
            HStack(spacing: 10) {
                Hint(m.status)
                if m.running == nil, let k = GameKind.allCases.first(where: { FileManager.default.fileExists(atPath: Paths.logFile($0)) }) {
                    Button(L("play.log")) { m.reveal(Paths.logFile(k)) }.buttonStyle(StoneButton())
                }
            }
        }
    }
}

let standardResolutions = ["1280x720", "1280x960", "1600x900", "1920x1080", "2560x1440", "3024x1964", "3840x2160"]

struct ScreenCard: View {
    @ObservedObject var m: Model
    var body: some View {
        Card(title: L("scr.title"), icon: "display") {
            Segmented(selection: $m.cfg.screenAuto, options: [(true, L("scr.auto")), (false, L("scr.manual"))])
            Hint(m.screen.summary, color: Retro.text)
            if m.screen.count > 1 { Hint(L("play.screenHint")) }
            FormRow(label: L("scr.mode")) {
                Segmented(selection: $m.cfg.windowed, options: [(false, L("scr.full")), (true, L("scr.window"))])
            }
            if m.cfg.screenAuto {
                Hint(L("scr.autoHint"))
                Hint("→ " + (Paths.env["EE_LAUNCHER_DEV"] != nil && !m.cfg.windowed ? "EE_RES=native · " : "") + "\(m.screen.hz) Hz", color: Retro.faint)
            } else {
                FormRow(label: L("scr.res")) {
                    HStack {
                        Picker("", selection: $m.cfg.resolution) {
                            ForEach(standardResolutions + (standardResolutions.contains(m.cfg.resolution) ? [] : [m.cfg.resolution]), id: \.self) { Text($0).tag($0) }
                        }.labelsHidden().frame(width: 160)
                        TextField("WxH", text: $m.cfg.resolution).textFieldStyle(.roundedBorder).frame(width: 110)
                    }
                }
                FormRow(label: L("scr.fps")) {
                    Picker("", selection: $m.cfg.fpsMode) {
                        Text(L("scr.fpsAuto", m.screen.hz)).tag("auto"); Text(L("scr.fpsFixed")).tag("fixed"); Text(L("scr.fpsOff")).tag("off")
                    }.labelsHidden().frame(width: 240)
                }
                if m.cfg.fpsMode == "fixed" {
                    FormRow(label: L("scr.fpsCap")) { Stepper(value: $m.cfg.fpsCap, in: 24...360, step: 5) { Text("\(m.cfg.fpsCap)").foregroundColor(Retro.text) } }
                }
            }
            if m.cfg.windowed { Hint(L("scr.windowHint")) }
        }
    }
}

// MARK: Einstellungen

struct SettingsPage: View {
    @ObservedObject var m: Model
    @AppStorage("ee4mac.lang") private var lang = "auto"
    var body: some View {
        PageHeader(title: L("set.title"), subtitle: L("set.sub"))
        Card(title: L("set.lang"), icon: "globe") {
            Segmented(selection: $lang, options: [("auto", L("set.langAuto")), ("de", "Deutsch"), ("en", "English")])
        }
        Card(title: L("set.game"), icon: "gamecontroller") {
            Toggle(L("set.camera"), isOn: $m.cfg.camera)
            Hint(L("set.cameraHint"))
            Groove()
            Toggle(L("set.retina"), isOn: $m.cfg.retina)
            Hint(L("set.retinaHint"))
        }
        Card(title: L("about.title"), icon: "arrow.triangle.2.circlepath") {
            Toggle(L("set.autoCheck"), isOn: $m.cfg.autoUpdateCheck)
            Hint(L("set.autoCheckHint"))
            Groove()
            FormRow(label: L("set.channel")) {
                Segmented(selection: $m.cfg.updateChannel, options: [("stable", L("set.channelStable")), ("beta", L("set.channelBeta"))])
            }
            Hint(L("set.channelHint"))
        }
        Card(title: L("set.mouse"), icon: "computermouse") {
            Toggle(L("set.mouseRel"), isOn: $m.cfg.mouseRelative)
            Hint(L("set.mouseHint"))
        }
        Card(title: L("set.music"), icon: "music.note") {
            Toggle(L("set.musicOn"), isOn: $m.cfg.musicOn)
            FormRow(label: L("set.musicGain")) {
                HStack { Slider(value: $m.cfg.musicGain, in: 0.25...2).frame(width: 220); Text(String(format: "%.0f %%", m.cfg.musicGain * 100)).foregroundColor(Retro.dim) }
            }.disabled(!m.cfg.musicOn)
            FormRow(label: L("set.instr")) {
                Picker("", selection: Binding(get: { m.cfg.gmdls.isEmpty }, set: { std in if std { m.cfg.gmdls = "" } else { m.pickGmdls() } })) {
                    Text(L("set.instrStd")).tag(true); Text(L("set.instrCustom")).tag(false)
                }.labelsHidden().frame(width: 260)
            }
            if !m.cfg.gmdls.isEmpty {
                HStack { Hint(m.cfg.gmdls, color: Retro.text); Button(L("set.instrPick")) { m.pickGmdls() }.buttonStyle(StoneButton()) }
            }
            Hint(L("set.instrHint"))
        }
        HStack { Button(L("set.reset")) { m.reset() }.buttonStyle(StoneButton()); if !m.status.isEmpty { Hint(m.status) } }
    }
}

// MARK: Multiplayer

struct MPPage: View {
    @ObservedObject var m: Model
    @State private var lan: [NetInfo.Addr] = NetInfo.lan
    @State private var ts: NetInfo.Addr? = NetInfo.tailscale
    func copy(_ s: String) { NSPasteboard.general.clearContents(); NSPasteboard.general.setString(s, forType: .string) }
    var body: some View {
        PageHeader(title: L("mp.title"), subtitle: L("mp.sub"))
        Card(title: L("mp.you"), icon: "desktopcomputer") {
            FormRow(label: L("mp.host")) { Text(NetInfo.hostName).foregroundColor(Retro.text).textSelection(.enabled) }
            if lan.isEmpty { FormRow(label: L("mp.ip")) { Text(L("mp.noIp")).foregroundColor(Retro.amber) } }
            ForEach(lan, id: \.ip) { a in
                FormRow(label: L("mp.ip") + " (\(a.iface))") {
                    HStack { Text(a.ip).foregroundColor(Retro.text).textSelection(.enabled); Button(L("mp.copy")) { copy(a.ip) }.buttonStyle(StoneButton()) }
                }
            }
            if let t = ts {
                FormRow(label: L("mp.tailscale")) {
                    HStack { Text(t.ip).foregroundColor(Retro.text).textSelection(.enabled); Button(L("mp.copy")) { copy(t.ip) }.buttonStyle(StoneButton()) }
                }
            }
            Button(L("mp.refresh")) { lan = NetInfo.lan; ts = NetInfo.tailscale }.buttonStyle(StoneButton())
        }
        Card(title: L("mp.vpn"), icon: "lock.shield") {
            if let t = ts {
                Toggle(L("mp.vpnOn"), isOn: $m.cfg.vpnOn).toggleStyle(.switch)
                if m.cfg.vpnOn {
                    Segmented(selection: $m.cfg.vpnRole, options: [("host", L("mp.vpnHost")), ("join", L("mp.vpnJoin"))])
                    if m.cfg.vpnRole == "join" {
                        FormRow(label: L("mp.vpnHostAddr")) {
                            TextField("100.x.y.z", text: $m.cfg.vpnHost).textFieldStyle(.roundedBorder).frame(width: 160)
                        }
                        if !m.cfg.vpnHost.isEmpty && !NetInfo.validIPv4(m.cfg.vpnHost.trimmingCharacters(in: .whitespaces)) {
                            Hint(L("mp.vpnInvalid"), color: Retro.amber)
                        } else { Hint(L("mp.vpnHostHint")) }
                        Hint(L("mp.vpnJoinNote"))
                    } else {
                        FormRow(label: L("mp.vpnMine")) {
                            HStack { Text(t.ip).foregroundColor(Retro.text).textSelection(.enabled); Button(L("mp.copy")) { copy(t.ip) }.buttonStyle(StoneButton()) }
                        }
                        Hint(L("mp.vpnHostNote"))
                    }
                }
            } else {
                Toggle(L("mp.vpnOn"), isOn: .constant(false)).toggleStyle(.switch).disabled(true)
                Hint(L("mp.vpnNone"), color: Retro.amber)
            }
        }
        Card(title: L("mp.lan"), icon: "wifi") {
            Hint(L("mp.lanHint"))
            Button(L("mp.openPrivacy")) {
                NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_LocalNetwork")!)
            }.buttonStyle(StoneButton())
        }
        Card(title: L("mp.ports"), icon: "point.3.connected.trianglepath.dotted") {
            Text("TCP/UDP " + NetInfo.ports).font(.system(size: 14, design: .monospaced)).foregroundColor(Retro.text)
            Hint(L("mp.portsHint"))
            Hint(L("mp.tsHint"))
            Hint(L("mp.same"))
            Hint(L("mp.neoee"), color: Retro.faint)
        }
    }
}

// MARK: Info & Updates

struct AboutPage: View {
    @ObservedObject var m: Model
    @ObservedObject var up: UpdateModel
    @State private var report = ""
    var body: some View {
        PageHeader(title: L("about.title"), subtitle: Paths.versionText + (UpdateCheck.parse(Paths.appVersion)?.pre != nil ? " · " + L("upd.beta") : ""))
        Card(title: L("about.check"), icon: "arrow.triangle.2.circlepath") {
            HStack(spacing: 10) {
                Button(L("about.check")) { up.check(m.channel) }.buttonStyle(BronzeButton()).disabled(up.busy)
                if up.busy && up.progress >= 0 { ProgressView(value: up.progress).frame(width: 140); Text(L("about.downloading", Int(up.progress * 100))).font(.system(size: 12)).foregroundColor(Retro.dim) }
            }
            if !up.message.isEmpty { Hint(up.message, color: up.newer ? Retro.text : Retro.dim) }
            if up.newer, let r = up.info {
                HStack {
                    if r.assetURL != nil { Button(L("about.download")) { up.download() }.buttonStyle(BronzeButton()).disabled(up.busy) }
                    Button(L("about.releasePage")) { if let u = URL(string: r.page) { NSWorkspace.shared.open(u) } }.buttonStyle(StoneButton())
                }
            }
        }
        Card(title: L("about.project"), icon: "link") {
            Button(Paths.projectURL) { NSWorkspace.shared.open(URL(string: Paths.projectURL)!) }.buttonStyle(InkLink())
        }
        Card(title: L("about.saves"), icon: "folder") {
            ForEach(GameKind.allCases) { k in
                HStack {
                    Text(L(k.titleKey)).foregroundColor(Retro.dim).frame(width: 190, alignment: .leading)
                    Button(L("about.saves")) { m.reveal(Paths.userDir(k)) }.buttonStyle(StoneButton())
                }
            }
            Button(L("about.logs")) { m.reveal(Paths.logs) }.buttonStyle(StoneButton())
        }
        Card(title: L("about.report"), icon: "ladybug") {
            Hint(L("about.reportHint"))
            Button(L("about.report")) {
                do { let z = try BugReport.make(settings: m.cfg, screen: m.screen); report = L("about.reportDone", BugReport.anonymize(z)); m.reveal(z) }
                catch { report = L("about.reportFail", error.localizedDescription) }
            }.buttonStyle(StoneButton())
            if !report.isEmpty { Hint(report) }
        }
        Hint(L("about.legal"), color: Retro.faint)
    }
}
