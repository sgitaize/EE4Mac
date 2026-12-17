// Views.swift - Oberfläche des Assistenten (hell/dunkel nach Systemeinstellung)
import SwiftUI
import AppKit

enum Style {
    static let accent = Color(red: 0.18, green: 0.45, blue: 0.85)
    static let orange = Color(red: 0.96, green: 0.52, blue: 0.16)
    static let okColor = Color(red: 0.20, green: 0.65, blue: 0.35)
    static let warnColor = Color(red: 0.90, green: 0.60, blue: 0.10)
    static let failColor = Color(red: 0.85, green: 0.25, blue: 0.22)
}

struct ContentView: View {
    @ObservedObject var m: Model
    var body: some View {
        HStack(spacing: 0) {
            Sidebar(m: m)
            Divider()
            VStack(spacing: 0) {
                Group {
                    switch m.page {
                    case .welcome: WelcomeView(m: m)
                    case .game: GameView(m: m)
                    case .requirements: RequirementsView(m: m)
                    case .target: TargetView(m: m)
                    case .build: BuildView(m: m)
                    case .done: DoneView(m: m)
                    }
                }
                .padding(.horizontal, 28).padding(.top, 24)
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
                Divider()
                Footer(m: m)
            }
        }
        .frame(width: 800, height: 580)
        .background(Color(nsColor: .windowBackgroundColor))
    }
}

struct Sidebar: View {
    @ObservedObject var m: Model
    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            VStack(alignment: .leading, spacing: 2) {
                // App-Symbol aus dem Bundle (art/EE4Mac.icns, von tools/make_installer.sh eingebunden)
                Image(nsImage: NSApplication.shared.applicationIconImage).resizable().frame(width: 44, height: 44).accessibilityHidden(true)
                Text("EE4Mac").font(.system(size: 20, weight: .bold)).padding(.top, 6)
                Text("Setup").font(.system(size: 13)).foregroundColor(.secondary)
            }.padding(.bottom, 26)
            ForEach(Page.allCases, id: \.rawValue) { p in
                HStack(spacing: 10) {
                    ZStack {
                        Circle().fill(p.rawValue < m.page.rawValue ? Style.okColor : p == m.page ? Style.accent : Color.secondary.opacity(0.25))
                            .frame(width: 22, height: 22)
                        if p.rawValue < m.page.rawValue {
                            Image(systemName: "checkmark").font(.system(size: 10, weight: .bold)).foregroundColor(.white)
                        } else {
                            Text("\(p.rawValue + 1)").font(.system(size: 11, weight: .semibold))
                                .foregroundColor(p == m.page ? .white : .secondary)
                        }
                    }
                    Text(p.title).font(.system(size: 13, weight: p == m.page ? .semibold : .regular))
                        .foregroundColor(p == m.page ? .primary : .secondary)
                }.padding(.vertical, 6)
            }
            Spacer()
        }
        .padding(22).frame(width: 190)
        .background(Color(nsColor: .underPageBackgroundColor).opacity(0.5))
    }
}

struct Footer: View {
    @ObservedObject var m: Model
    var body: some View {
        HStack {
            switch m.page {
            case .welcome:
                Spacer()
                Button(tr("Fortfahren", "Continue")) { m.next() }.keyboardShortcut(.defaultAction).disabled(!m.canGoNext)
            case .game, .requirements, .target:
                Button(tr("Zurück", "Back")) { m.back() }
                Spacer()
                Button(m.page == .target ? tr("Bauen starten", "Start building") : tr("Fortfahren", "Continue")) { m.next() }
                    .keyboardShortcut(.defaultAction).disabled(!m.canGoNext)
            case .build:
                switch m.state {
                case .running: Spacer(); Button(tr("Abbrechen", "Cancel")) { m.cancel() }
                case .failed:
                    Button(tr("Zurück", "Back")) { m.back() }
                    Spacer()
                    Button(tr("Log anzeigen", "Show log")) { m.showLogFile() }
                    Button(tr("Erneut versuchen", "Try again")) { m.retry() }.keyboardShortcut(.defaultAction)
                case .cancelled:
                    Button(tr("Zurück", "Back")) { m.back() }
                    Spacer()
                    Button(tr("Log anzeigen", "Show log")) { m.showLogFile() }
                    Button(tr("Erneut versuchen", "Try again")) { m.retry() }.keyboardShortcut(.defaultAction)
                default: Spacer()
                }
            case .done:
                Button(tr("Setup beenden", "Quit setup")) { m.quit() }
                Spacer()
                Button(tr("EE4Mac öffnen", "Open EE4Mac")) { m.launchGame() }.keyboardShortcut(.defaultAction)
            }
        }
        .controlSize(.large)
        .padding(.horizontal, 28).padding(.vertical, 14)
    }
}

// MARK: - Seiten

struct Heading: View {
    let title: String, sub: String?
    init(_ t: String, _ s: String? = nil) { title = t; sub = s }
    var body: some View {
        VStack(alignment: .leading, spacing: 5) {
            Text(title).font(.system(size: 24, weight: .bold))
            if let s = sub { Text(s).font(.system(size: 13)).foregroundColor(.secondary).fixedSize(horizontal: false, vertical: true) }
        }.padding(.bottom, 14)
    }
}

struct Bullet: View {
    let icon: String, color: Color, text: String
    var body: some View {
        HStack(alignment: .top, spacing: 10) {
            Image(systemName: icon).foregroundColor(color).frame(width: 18).padding(.top, 1)
            Text(text).font(.system(size: 13)).fixedSize(horizontal: false, vertical: true)
        }
    }
}

struct WelcomeView: View {
    @ObservedObject var m: Model
    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            Heading(tr("Willkommen bei EE4Mac", "Welcome to EE4Mac"),
                    tr("Aus Ihrer eigenen Kopie von Empire Earth (mit „Zeitalter der Eroberungen“) wird auf diesem Mac eine native App gebaut, die ohne Windows-Emulation läuft.",
                       "EE4Mac builds a native app from your own copy of Empire Earth (with The Art of Conquest) on this Mac. It runs without Windows emulation."))
            VStack(alignment: .leading, spacing: 11) {
                Bullet(icon: "opticaldisc", color: Style.accent, text: tr("Benötigt werden: der GOG-Installer von Empire Earth Gold (Besitznachweis, auch über G2A) und NeoEE_Setup.exe von neoee.net.", "You need: the GOG installer of Empire Earth Gold (proof of ownership, also via G2A) and NeoEE_Setup.exe from neoee.net."))
                Bullet(icon: "square.stack.3d.up", color: Style.accent, text: tr("Es entsteht eine App für beide Spiele: Empire Earth und Zeitalter der Eroberungen. Der Launcher wählt das Spiel.", "One app for both games: Empire Earth and The Art of Conquest. The launcher picks the game."))
                Bullet(icon: "lock.shield", color: Style.okColor, text: tr("Dieser Installer enthält weder das Spiel noch Spielcode noch NeoEE. Er bringt nur eigenen Code und freie Werkzeuge mit.", "This installer contains neither the game, game code nor NeoEE. It only ships our own code and free tools."))
                Bullet(icon: "hammer", color: Style.accent, text: tr("Die App wird jetzt auf Ihrem Mac aus Ihren Spieldateien gebaut. Das dauert je nach Mac 15 bis 45 Minuten.", "The app is built on your Mac from your game files. Depending on the Mac this takes 15 to 45 minutes."))
                Bullet(icon: "person.fill", color: Style.warnColor, text: tr("Es entsteht nichts zur Weitergabe. Die gebaute App ist nur für Ihren eigenen Gebrauch.", "Nothing here is meant to be shared. The built app is for your own use only."))
            }
            if let p = m.kitProblem {
                Text(p).font(.system(size: 12)).foregroundColor(Style.failColor).padding(.top, 14)
            }
            Spacer()
        }
    }
}

struct SourceRow: View {
    @ObservedObject var m: Model
    let kind: InputKind
    let title: String, hint: String
    var optional = false
    var badge: String? = nil
    var url: URL? { switch kind { case .gog: return m.gog; case .neoee: return m.neoee; case .german: return m.german } }
    var state: InputState { switch kind { case .gog: return m.gogState; case .neoee: return m.neoeeState; case .german: return m.germanState } }
    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack(spacing: 8) {
                switch state {
                case .none: Image(systemName: optional ? "circle.dashed" : "circle").foregroundColor(.secondary).frame(width: 18)
                case .checking: StatusIcon(level: .pending).frame(width: 18)
                case .ok: StatusIcon(level: .ok).frame(width: 18)
                case .bad: StatusIcon(level: .fail).frame(width: 18)
                }
                Text(title).font(.system(size: 13, weight: .semibold))
                if let b = badge { Text(b).font(.system(size: 11)).foregroundColor(.secondary) }
                else if optional { Text(tr("optional", "optional")).font(.system(size: 11)).foregroundColor(.secondary) }
                Spacer()
                if url != nil { Button(tr("Entfernen", "Remove")) { m.clear(kind) }.controlSize(.small) }
                Button(tr("Wählen …", "Choose …")) { m.choose(kind) }.controlSize(.small)
            }
            Text(url?.path ?? hint).font(.system(size: 11, design: .monospaced)).lineLimit(1).truncationMode(.middle)
                .foregroundColor(url == nil ? .secondary : .primary).padding(.leading, 26)
            switch state {
            case .ok(let t): Text(t).font(.system(size: 11)).foregroundColor(Style.okColor).padding(.leading, 26)
            case .bad(let t): Text(t).font(.system(size: 11)).foregroundColor(Style.failColor).padding(.leading, 26).fixedSize(horizontal: false, vertical: true)
            case .checking: Text(tr("wird geprüft …", "checking …")).font(.system(size: 11)).foregroundColor(.secondary).padding(.leading, 26)
            case .none: EmptyView()
            }
        }
        .onDrop(of: [.fileURL], isTargeted: nil) { providers in dropProviders(providers) { m.handleDrop($0, as: kind) }; return true }
    }
}

/// Abgelegte Datei-URLs aus Drag & Drop einsammeln
func dropProviders(_ providers: [NSItemProvider], _ done: @escaping ([URL]) -> Void) {
    var urls: [URL] = []; let g = DispatchGroup()
    for p in providers {
        g.enter()
        p.loadItem(forTypeIdentifier: "public.file-url", options: nil) { item, _ in
            if let d = item as? Data, let u = URL(dataRepresentation: d, relativeTo: nil) { DispatchQueue.main.async { urls.append(u); g.leave() } }
            else { g.leave() }
        }
    }
    g.notify(queue: .main) { done(urls) }
}

struct GameView: View {
    @ObservedObject var m: Model
    @State private var dropTargeted = false
    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            Heading(tr("Spieldateien", "Game files"), tr("Das Setup sucht die Dateien selbst (Downloads, Schreibtisch, Spotlight). Sonst ziehen Sie sie einfach in dieses Fenster. Es wird nichts hochgeladen.", "Setup looks for the files itself (Downloads, Desktop, Spotlight). Otherwise just drag them into this window. Nothing is uploaded."))
            VStack(alignment: .leading, spacing: 11) {
                SourceRow(m: m, kind: .gog, title: tr("GOG-Installer oder installierter GOG-Ordner", "GOG installer or installed GOG folder"),
                          hint: m.searching ? tr("wird gesucht …", "searching …") : "setup_empire_earth_gold_….exe")
                SourceRow(m: m, kind: .neoee, title: "NeoEE_Setup.exe (NeoEE 2.0.0.5)",
                          hint: m.searching ? tr("wird gesucht …", "searching …") : tr("noch nicht gefunden", "not found yet"))
                HStack(spacing: 4) {
                    Text(tr("Noch nicht geladen?", "Not downloaded yet?")).font(.system(size: 11)).foregroundColor(.secondary)
                    Link("www.neoee.net", destination: Paths.neoeeURL).font(.system(size: 11))
                    Text("·").foregroundColor(.secondary)
                    Link("GOG: Empire Earth Gold Edition", destination: Paths.gogURL).font(.system(size: 11))
                    Spacer()
                    Button(tr("Erneut suchen", "Search again")) { m.autoFind() }.controlSize(.small).disabled(m.searching)
                }.padding(.leading, 26)
                HStack(spacing: 10) {
                    Text(tr("Spielsprache", "Game language")).font(.system(size: 13, weight: .semibold)).padding(.leading, 26)
                    Picker("", selection: $m.lang) { Text("Deutsch").tag("de"); Text("English").tag("en") }
                        .pickerStyle(.segmented).frame(width: 190).labelsHidden()
                }
                if m.lang == "de" {
                    SourceRow(m: m, kind: .german, title: tr("German Patch V2 (deutsche Sprachausgabe)", "German Patch V2 (German voices)"),
                              hint: m.searching ? tr("wird gesucht …", "searching …") : tr("nicht gefunden – ohne ihn bleibt die Sprachausgabe englisch", "not found – without it voices stay English"),
                              badge: tr("empfohlen", "recommended"))
                    if m.german == nil {
                        Text(tr("Ohne den German Patch bekommen Sie deutsche Menüs und Texte, aber englische Sprachausgabe und Kampagnen. Den Patch (EmpireEarth_GerPatchV2.exe) haben Sie evtl. aus der Empire-Earth-Community; legen Sie ihn in Downloads und wählen „Erneut suchen“.", "Without the German Patch you get German menus and texts, but English voices and campaigns. The patch (EmpireEarth_GerPatchV2.exe) may come from the Empire Earth community; put it in Downloads and press “Search again”."))
                            .font(.system(size: 11)).foregroundColor(.secondary).fixedSize(horizontal: false, vertical: true).padding(.leading, 26)
                    }
                } else {
                    Text(tr("Englisch braucht keinen Patch.", "English needs no patch.")).font(.system(size: 11)).foregroundColor(.secondary).padding(.leading, 26)
                }
                if let n = m.dropNote { Text(n).font(.system(size: 11)).foregroundColor(Style.failColor).padding(.leading, 26) }
            }
            Divider().padding(.vertical, 10)
            HStack {
                Image(systemName: "folder").foregroundColor(.secondary)
                Text(m.gameDir.path).font(.system(size: 11, design: .monospaced)).lineLimit(1).truncationMode(.middle)
                Spacer()
                Button(tr("Ändern …", "Change …")) { m.chooseGameDir() }.controlSize(.small)
            }
            Text(tr("Hierhin werden die vorbereiteten Spieldateien (rund 1,5 GB) gelegt. Den Ordner danach nicht verschieben.", "The prepared game files (about 1.5 GB) go here. Do not move the folder afterwards."))
                .font(.system(size: 11)).foregroundColor(.secondary)
            Spacer()
        }
        .overlay(RoundedRectangle(cornerRadius: 8).stroke(Style.accent, lineWidth: dropTargeted ? 2 : 0).padding(-8))
        .onDrop(of: [.fileURL], isTargeted: $dropTargeted) { providers in dropProviders(providers) { m.handleDrop($0) }; return true }
    }
}

struct StatusIcon: View {
    let level: Level
    var body: some View {
        switch level {
        case .ok: Image(systemName: "checkmark.circle.fill").foregroundColor(Style.okColor)
        case .warn: Image(systemName: "exclamationmark.triangle.fill").foregroundColor(Style.warnColor)
        case .fail: Image(systemName: "xmark.octagon.fill").foregroundColor(Style.failColor)
        case .pending: ProgressView().controlSize(.small).scaleEffect(0.7)
        }
    }
}

struct RequirementsView: View {
    @ObservedObject var m: Model
    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            Heading(tr("Voraussetzungen", "Requirements"), tr("Beim Bauen werden mehrere Gigabyte Speicher und die Entwicklerwerkzeuge von Apple gebraucht.", "Building needs several gigabytes of space and Apple's developer tools."))
            VStack(alignment: .leading, spacing: 12) {
                ForEach(m.reqs) { r in
                    HStack(alignment: .top, spacing: 10) {
                        StatusIcon(level: r.level).frame(width: 18).padding(.top, 1)
                        VStack(alignment: .leading, spacing: 2) {
                            Text(r.title).font(.system(size: 13, weight: .semibold))
                            Text(r.detail).font(.system(size: 12)).foregroundColor(.secondary).fixedSize(horizontal: false, vertical: true)
                        }
                    }
                }
            }
            if m.cltMissing {
                HStack(spacing: 10) {
                    Button(m.waitingForCLT ? tr("Installation läuft …", "Installing …") : tr("Command Line Tools installieren", "Install Command Line Tools")) { m.installCLT() }
                        .disabled(m.waitingForCLT)
                    if m.waitingForCLT { ProgressView().controlSize(.small) }
                }.padding(.top, 16)
                Text(tr("Es öffnet sich ein Fenster von macOS, in dem Sie die Installation bestätigen. Danach geht es hier automatisch weiter.", "macOS opens a window where you confirm the installation. This window then continues automatically."))
                    .font(.system(size: 11)).foregroundColor(.secondary).padding(.top, 6)
            }
            Button(tr("Erneut prüfen", "Check again")) { m.refreshRequirements() }.padding(.top, 16)
            Spacer()
        }
    }
}

struct TargetView: View {
    @ObservedObject var m: Model
    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            Heading(tr("Ziel", "Target"), tr("Die fertige App erhält den Namen „\(Paths.appName)“.", "The finished app is named “\(Paths.appName)”."))
            Picker(tr("Installieren in", "Install to"), selection: $m.useUserApps) {
                Text("/Applications").tag(false).disabled(!m.systemAppsWritable)
                Text(tr("~/Applications (nur für mich)", "~/Applications (just me)")).tag(true)
            }
            .pickerStyle(.radioGroup).onChange(of: m.useUserApps) { _ in m.refreshExisting() }
            if !m.systemAppsWritable {
                Text(tr("In /Applications darf mit Ihrem Benutzerkonto nicht geschrieben werden. Die App kommt deshalb nach ~/Applications.", "Your account cannot write to /Applications. The app goes to ~/Applications instead."))
                    .font(.system(size: 12)).foregroundColor(.secondary).padding(.top, 6)
            }
            HStack(spacing: 8) {
                Image(systemName: "app.badge.checkmark").foregroundColor(Style.accent)
                Text(m.targetApp.path).font(.system(size: 12, design: .monospaced)).lineLimit(2).truncationMode(.middle)
            }
            .padding(10).frame(maxWidth: .infinity, alignment: .leading)
            .background(RoundedRectangle(cornerRadius: 8).fill(Color.secondary.opacity(0.1))).padding(.top, 14)
            if m.existingApp {
                Label(tr("Dort liegt schon eine App mit diesem Namen. Sie wird ersetzt, sobald das Bauen erfolgreich war.", "An app with this name is already there. It is replaced once the build succeeded."), systemImage: "arrow.triangle.2.circlepath")
                    .font(.system(size: 12)).foregroundColor(Style.warnColor).padding(.top, 10)
            }
            Text(tr("Spielstände und Einstellungen liegen in ~/Library/Application Support/EE4Mac. Sie bleiben bei Updates erhalten.", "Saved games and settings live in ~/Library/Application Support/EE4Mac. They survive updates."))
                .font(.system(size: 12)).foregroundColor(.secondary).padding(.top, 14)
            Spacer()
        }
    }
}

struct BuildView: View {
    @ObservedObject var m: Model
    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            switch m.state {
            case .failed(let msg):
                Heading(tr("Das hat nicht geklappt", "That did not work"))
                HStack(alignment: .top, spacing: 10) {
                    Image(systemName: "xmark.octagon.fill").foregroundColor(Style.failColor).font(.system(size: 20))
                    Text(msg).font(.system(size: 14)).fixedSize(horizontal: false, vertical: true)
                }.padding(12).frame(maxWidth: .infinity, alignment: .leading)
                    .background(RoundedRectangle(cornerRadius: 8).fill(Style.failColor.opacity(0.1)))
                Text(tr("Mit „Log anzeigen“ öffnen Sie die vollständige Protokolldatei (~/Library/Logs/EE4Mac/setup.log). „Erneut versuchen“ startet den Bau noch einmal.", "“Show log” opens the full log (~/Library/Logs/EE4Mac/setup.log). “Try again” restarts the build."))
                    .font(.system(size: 12)).foregroundColor(.secondary).padding(.top, 10)
            case .cancelled:
                Heading(tr("Abgebrochen", "Cancelled"), tr("Das Bauen wurde beendet. Die bisherige App am Zielort blieb unverändert.", "The build was stopped. An existing app at the target was left unchanged."))
            default:
                Heading(tr("App wird gebaut", "Building the app"), tr("Bitte den Mac währenddessen eingeschaltet lassen. Der Ruhezustand ist bis zum Ende gesperrt.", "Please keep the Mac switched on. Sleep is blocked until the end."))
                ProgressView(value: m.percent, total: 100).progressViewStyle(.linear)
                HStack {
                    Text(m.stepCount > 0 ? tr("Schritt \(m.stepIndex) von \(m.stepCount): \(m.stepText)", "Step \(m.stepIndex) of \(m.stepCount): \(m.stepText)") : m.stepText)
                        .font(.system(size: 13, weight: .semibold))
                    Spacer()
                    Text("\(Int(m.percent)) %").font(.system(size: 13, design: .monospaced)).foregroundColor(.secondary)
                }.padding(.top, 8)
                HStack {
                    Text(tr("Verstrichen: \(Sys.ago(m.elapsed))", "Elapsed: \(Sys.ago(m.elapsed))"))
                    Spacer()
                    Text(m.remaining.map { tr("Noch \(Sys.rough($0))", "About \(Sys.rough($0)) left") } ?? tr("Restzeit wird geschätzt …", "Estimating remaining time …"))
                }.font(.system(size: 12)).foregroundColor(.secondary).padding(.top, 2)
            }
            DisclosureGroup(isExpanded: $m.showLog) {
                LogView(lines: m.logLines)
            } label: {
                Text(tr("Log (letzte \(min(m.logLines.count, 500)) Zeilen)", "Log (last \(min(m.logLines.count, 500)) lines)")).font(.system(size: 12, weight: .medium))
            }.padding(.top, 16)
            Spacer(minLength: 8)
        }
        .padding(.bottom, 8)
    }
}

struct LogView: View {
    let lines: [String]
    var body: some View {
        ScrollViewReader { proxy in
            ScrollView {
                VStack(alignment: .leading, spacing: 0) {
                    ForEach(Array(lines.enumerated()), id: \.offset) { i, l in
                        Text(l.isEmpty ? " " : l).font(.system(size: 11, design: .monospaced))
                            .foregroundColor(l.hasPrefix("▸") ? Style.accent : .primary)
                            .frame(maxWidth: .infinity, alignment: .leading).textSelection(.enabled)
                    }
                    Color.clear.frame(height: 1).id("end")
                }.padding(8)
            }
            .frame(height: 230)
            .background(RoundedRectangle(cornerRadius: 6).fill(Color(nsColor: .textBackgroundColor)))
            .overlay(RoundedRectangle(cornerRadius: 6).stroke(Color.secondary.opacity(0.3)))
            .onChange(of: lines.count) { n in if n > 0 { proxy.scrollTo("end", anchor: .bottom) } }
        }
    }
}

struct DoneView: View {
    @ObservedObject var m: Model
    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack(spacing: 12) {
                Image(systemName: "checkmark.seal.fill").font(.system(size: 34)).foregroundColor(Style.okColor)
                VStack(alignment: .leading) {
                    Text(tr("Fertig", "Done")).font(.system(size: 24, weight: .bold))
                    Text(tr("Gebaut in \(Sys.ago(m.elapsed)): \(Paths.appName)", "Built in \(Sys.ago(m.elapsed)): \(Paths.appName)")).font(.system(size: 13)).foregroundColor(.secondary)
                }
            }.padding(.bottom, 16)
            VStack(alignment: .leading, spacing: 11) {
                Bullet(icon: "shield.lefthalf.filled", color: Style.warnColor,
                       text: tr("Gatekeeper: Die App ist nur ad hoc signiert. Falls macOS beim ersten Start meldet, sie könne nicht geprüft werden, öffnen Sie sie per Rechtsklick → Öffnen oder unter Systemeinstellungen → Datenschutz & Sicherheit → „Dennoch öffnen“.",
                                "Gatekeeper: the app is only ad-hoc signed. If macOS says it cannot be verified on first launch, right-click → Open, or System Settings → Privacy & Security → “Open Anyway”."))
                Bullet(icon: "network", color: Style.accent,
                       text: tr("Lokales Netzwerk: Für Mehrspieler fragt macOS beim ersten Start nach dem Zugriff auf das lokale Netzwerk. Erlauben Sie es, sonst findet das Spiel keine Mitspieler.",
                                "Local network: for multiplayer macOS asks for local network access on first launch. Allow it, or the game finds no other players."))
                Bullet(icon: "folder", color: Style.accent,
                       text: tr("Spielstände und Einstellungen: ~/Library/Application Support/EE4Mac. Logs: ~/Library/Logs/EE4Mac.",
                                "Saved games and settings: ~/Library/Application Support/EE4Mac. Logs: ~/Library/Logs/EE4Mac."))
                Bullet(icon: "hand.raised", color: Style.okColor,
                       text: tr("Bitte die App nicht weitergeben. Sie enthält Teile Ihrer Spieldateien in übersetzter Form.",
                                "Please do not share the app. It contains parts of your game files in translated form."))
            }
            Spacer()
        }
    }
}
