// Model.swift - Zustand, Startplan (Umgebung + Kommandozeile) und Spielstart.
import SwiftUI
import AppKit

enum Page: String, CaseIterable, Identifiable {
    case play, settings, mp, about
    var id: String { rawValue }
    var titleKey: String { "nav." + rawValue }
    var symbol: String {
        switch self { case .play: return "play.fill"; case .settings: return "slider.horizontal.3"; case .mp: return "network"; case .about: return "info.circle" }
    }
}

/// Was beim Start passiert: Programm, Arbeitsordner, Umgebung (nur Spiel-Variablen) - rein berechnet, ohne Start.
struct LaunchPlan {
    var exe: String
    var cwd: String
    var env: [String: String]          // komplette Umgebung des Kindprozesses
    var gameVars: [String: String]     // nur EE_*, EM4_*, HLE_* (für Anzeige und Test)
    var log: String
    var problems: [String]

    var dump: String {
        var t = "exe: \(exe)\ncwd: \(cwd)\nlog: \(log)\n"
        for k in gameVars.keys.sorted() { t += "env: \(k)=\(gameVars[k]!)\n" }
        if !problems.isEmpty { t += "problems: " + problems.joined(separator: " | ") + "\n" }
        return t
    }
}

enum Planner {
    /// Variablen, die der Launcher vollständig selbst bestimmt: Reste aus der Umgebung des Launchers werden entfernt.
    static let managed = ["EE_RES", "EE_WINDOW", "EE_FPSCAP", "EM4_DISPLAY", "EE_DISPLAY_ID", "EE_CAMERA", "EE_MOUSE_RELATIVE", "EE_HIDPI",
                          "EE_NOMUSIC", "EE_MUSIC_GAIN", "EE_GMDLS"]

    static func plan(_ kind: GameKind, _ cfg: Settings, screen: ScreenSpec, base: [String: String] = Paths.env,
                     tailscaleIP: String? = NetInfo.tailscale?.ip) -> LaunchPlan {
        var env = base
        for k in managed { env.removeValue(forKey: k) }
        if cfg.vpnOn { for k in ["HLE_BIND_ADDR", "HLE_BROADCAST_TO"] { env.removeValue(forKey: k) } }
        var problems: [String] = []
        var exe: String, cwd: String
        if let c = Paths.bundleContents, Paths.env["EE_LAUNCHER_DEV"] == nil {
            // installierte App: wie installer/kit/start
            exe = c + "/MacOS/" + kind.binary
            cwd = c + "/Resources"
            let res = c + "/Resources", gb = Paths.gameBase
            env["EE_GAME"] = gb + "/" + kind.gameDir
            env["EE_BUILD"] = res + "/" + kind.resDir
            env["EE_BASEGAME"] = gb + "/EmpireEarth"
        } else {
            // Entwicklerstand: build/ee bzw. build/eeaoc im Checkout, Spielordner wie im Programm voreingestellt (~/Games/...)
            let root = Paths.devRoot
            exe = root + "/build/" + kind.binary
            cwd = root
            env["EE_GAME"] = Paths.gameBase + "/" + kind.gameDir
            if kind == .aoc { env["EE_BASEGAME"] = Paths.gameBase + "/EmpireEarth" }
        }
        if !FileManager.default.isExecutableFile(atPath: exe) { problems.append(L("play.missing", exe)) }
        if let g = env["EE_GAME"], !FileManager.default.fileExists(atPath: g) { problems.append(L("play.missingGame", g)) }

        // Bildschirm: Spiel auf dem Bildschirm des Launcher-Fensters. EE_DISPLAY_ID (CGDirectDisplayID) hat Vorrang, das Spiel sucht
        // den passenden SDL-Bildschirm selbst (vendor screen.c); EM4_DISPLAY (NSScreen-Index) nur, wenn keine ID bekannt ist.
        if screen.displayID != 0 { env["EE_DISPLAY_ID"] = String(screen.displayID) } else { env["EM4_DISPLAY"] = String(screen.index) }
        if cfg.windowed { env["EE_WINDOW"] = "1" }
        if cfg.screenAuto {
            // ohne EE_RES wählt das Spiel selbst (main.c): Vollbild die Pixel des Bildschirms (über EE_NATIVE_MAX die Hälfte),
            // Fenster 90 % des Bildschirms mit seinem Seitenverhältnis
            env["EE_RES"] = nil
            env["EE_FPSCAP"] = String(screen.hz)
        } else {
            env["EE_RES"] = cfg.resolution
            switch cfg.fpsMode {
            case "fixed": env["EE_FPSCAP"] = String(max(1, cfg.fpsCap))
            case "off": env["EE_FPSCAP"] = "0"
            default: env["EE_FPSCAP"] = String(screen.hz)
            }
        }
        if !cfg.retina { env["EE_HIDPI"] = "0" }
        if !cfg.camera && kind == .ee { env["EE_CAMERA"] = "0" }
        if cfg.mouseRelative { env["EE_MOUSE_RELATIVE"] = "1" }
        if !cfg.musicOn { env["EE_NOMUSIC"] = "1" }
        else if abs(cfg.musicGain - 1) > 0.001 { env["EE_MUSIC_GAIN"] = String(format: "%.2f", cfg.musicGain) }
        if !cfg.gmdls.isEmpty {
            if FileManager.default.fileExists(atPath: cfg.gmdls) { env["EE_GMDLS"] = cfg.gmdls } else { problems.append("gm.dls: " + cfg.gmdls) }
        }
        // Multiplayer über Tailscale: Host bindet auf die eigene 100.x-Adresse, Beitretender schickt die LAN-Suche an den Host.
        // HLE_NET_ALLOW wird nicht gesetzt (kein Filter, der Broadcast 255.255.255.255 und 100.x ohnehin durchlässt).
        // Ohne Tailscale-Adresse bleibt das LAN-Verhalten unverändert.
        if cfg.vpnOn, let ts = tailscaleIP {
            if cfg.vpnRole == "join" {
                let h = cfg.vpnHost.trimmingCharacters(in: .whitespaces)
                if NetInfo.validIPv4(h) { env["HLE_BROADCAST_TO"] = h } else { problems.append(L("mp.vpnBadHost")) }
            } else { env["HLE_BIND_ADDR"] = ts }
        }
        let vars = env.filter { $0.key.hasPrefix("EE_") || $0.key.hasPrefix("EM4_") || $0.key.hasPrefix("HLE_") }
        return LaunchPlan(exe: exe, cwd: cwd, env: env, gameVars: vars, log: Paths.logFile(kind), problems: problems)
    }
}

@MainActor
final class Model: ObservableObject {
    @Published var page: Page = .play
    @Published var cfg = Settings.load() { didSet { if cfg != oldValue { cfg.save() } } }
    var channel: UpdateChannel { UpdateChannel(rawValue: cfg.updateChannel) ?? .stable }
    @Published var screen = ScreenSpec()
    @Published var running: GameKind?
    @Published var pid: Int32 = 0
    @Published var status = ""
    @Published var stopping = false
    @Published var stuck: [HungGame.Proc] = []
    @Published var outsideRunning = false
    var process: Process?
    private var poll: Timer?

    init() {
        if let p = Paths.env["EE_LAUNCHER_PAGE"], let pg = Page(rawValue: p) { page = pg }
        if let v = Paths.env["EE_LAUNCHER_VPN"] {      // Test (Schnappschuss): "host" | "join[:IP]"
            cfg.vpnOn = true; cfg.vpnRole = v.hasPrefix("join") ? "join" : "host"
            if let i = v.firstIndex(of: ":") { cfg.vpnHost = String(v[v.index(after: i)...]) }
        }
        updateScreen()
        poll = Timer.scheduledTimer(withTimeInterval: 2, repeats: true) { [weak self] _ in Task { @MainActor in self?.tick() } }
    }

    /// Bildschirm des Launcher-Fensters (Fenster auf einem anderen Bildschirm: Spiel startet dort)
    func updateScreen() {
        if let s = Paths.env["EE_LAUNCHER_SCREEN"], let sp = ScreenSpec.parse(s) { screen = sp; return }
        let w = NSApp?.windows.first(where: { $0.isVisible && $0.canBecomeMain }) ?? NSApp?.windows.first
        let sp = ScreenSpec.of(w?.screen ?? NSScreen.main)
        if sp != screen { screen = sp }
    }

    func tick() {
        updateScreen()
        let procs = HungGame.processes()
        outsideRunning = running == nil && procs.contains { !$0.zombie && !$0.exiting }
        let bad = procs.filter { $0.zombie || $0.exiting }
        if bad.isEmpty { stuck = [] } else { Task { let s = await HungGame.findStuck(recheck: 3); self.stuck = s } }
    }

    func launch(_ kind: GameKind) {
        guard running == nil else { return }
        updateScreen()
        let p = Planner.plan(kind, cfg, screen: screen)
        if let first = p.problems.first { status = first; return }
        let fm = FileManager.default
        try? fm.createDirectory(atPath: Paths.logs, withIntermediateDirectories: true)
        if fm.fileExists(atPath: p.log) { let old = p.log.replacingOccurrences(of: ".log", with: ".1.log"); try? fm.removeItem(atPath: old); try? fm.moveItem(atPath: p.log, toPath: old) }
        fm.createFile(atPath: p.log, contents: nil)
        guard let fh = FileHandle(forWritingAtPath: p.log) else { status = L("play.startFail", p.log); return }
        let proc = Process()
        proc.executableURL = URL(fileURLWithPath: p.exe)
        proc.currentDirectoryURL = URL(fileURLWithPath: p.cwd)
        proc.environment = p.env
        proc.standardOutput = fh; proc.standardError = fh; proc.standardInput = FileHandle.nullDevice
        proc.terminationHandler = { [weak self] pr in
            let code = pr.terminationStatus
            Task { @MainActor in self?.ended(code, kind: kind) }
        }
        do { try proc.run() } catch { status = L("play.startFail", error.localizedDescription); return }
        process = proc; pid = proc.processIdentifier; running = kind
        status = L("play.started", L(kind.titleKey))
    }

    private func ended(_ code: Int32, kind: GameKind) {
        let byUs = stopping && (code == 143 || code == SIGTERM || code == SIGKILL)
        running = nil; process = nil; pid = 0; stopping = false
        status = code == 0 || byUs ? L("play.ended") : L("play.endedCode", Int(code), Paths.logFile(kind))
    }

    /// „Spiel beenden“: erst SIGTERM (geordnet), nach 6 s SIGKILL
    func quitGame() {
        guard let p = process else { return }
        stopping = true; p.terminate()
        let id = p.processIdentifier
        DispatchQueue.main.asyncAfter(deadline: .now() + 6) { [weak self] in
            if let s = self, s.stopping, s.pid == id { kill(id, SIGKILL) }
        }
    }
    func forceQuit() { if pid > 0 { stopping = true; kill(pid, SIGKILL) } }
    func killStuck() { for p in stuck { kill(p.pid, SIGKILL) } }

    func reset() { cfg = Settings(); status = L("set.resetDone") }

    func reveal(_ path: String) {
        let u = URL(fileURLWithPath: path)
        if FileManager.default.fileExists(atPath: path) { NSWorkspace.shared.activateFileViewerSelecting([u]) }
        else { NSWorkspace.shared.open(u.deletingLastPathComponent()) }
    }
    func pickGmdls() {
        let p = NSOpenPanel(); p.canChooseDirectories = false
        if p.runModal() == .OK, let u = p.url { cfg.gmdls = u.path }
    }
}
