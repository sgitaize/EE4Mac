// App.swift - Einstieg, Fenster, Testhilfen (EE_LAUNCHER_SNAPSHOT / _SIZE / _PAGE / _SCREEN, --dry-run).
import SwiftUI
import AppKit

final class AppDelegate: NSObject, NSApplicationDelegate {
    func applicationDidFinishLaunching(_ n: Notification) {
        let snapshot = Paths.env["EE_LAUNCHER_SNAPSHOT"]
        if snapshot == nil { Paths.migrateOldData() }
        NSApp.setActivationPolicy(snapshot != nil ? .accessory : .regular)
        if snapshot == nil { NSApp.activate(ignoringOtherApps: true) }
        if let path = snapshot {
            if let sz = Paths.env["EE_LAUNCHER_SIZE"]?.split(separator: "x").compactMap({ Double($0) }), sz.count == 2 {
                DispatchQueue.main.asyncAfter(deadline: .now() + 0.8) { NSApp.windows.first?.setContentSize(NSSize(width: sz[0], height: sz[1])) }
            }
            DispatchQueue.main.asyncAfter(deadline: .now() + 2.0) { Self.snapshot(path) }
        }
    }
    func applicationShouldTerminateAfterLastWindowClosed(_ app: NSApplication) -> Bool { true }

    /// Fensterinhalt als PNG speichern und beenden (kein Spiel, kein Bildschirmzugriff nötig)
    static func snapshot(_ path: String) {
        guard let v = NSApp.windows.first?.contentView, let rep = v.bitmapImageRepForCachingDisplay(in: v.bounds) else { exit(2) }
        v.cacheDisplay(in: v.bounds, to: rep)
        if let png = rep.representation(using: .png, properties: [:]) {
            try? png.write(to: URL(fileURLWithPath: path))
            FileHandle.standardError.write(Data("launcher: snapshot \(path)\n".utf8))
            exit(0)
        }
        exit(3)
    }
}

/// Trockenlauf ohne Fenster: launcher --dry-run ee|aoc [--screen WxH@S:HZ] [--screens N] [--index I] [--window] [--manual WxH] [--fps auto|N|off] ...
/// gibt Programm, Arbeitsordner und Spiel-Umgebung aus; startet nichts.
func dryRun(_ args: [String]) -> Never {
    func opt(_ n: String) -> String? { args.firstIndex(of: n).flatMap { $0 + 1 < args.count ? args[$0 + 1] : nil } }
    let kind = args.contains("aoc") ? GameKind.aoc : GameKind.ee
    var cfg = Settings.load()
    var scr = ScreenSpec.parse(opt("--screen") ?? "1440x900@2:60", index: Int(opt("--index") ?? "0") ?? 0, count: Int(opt("--screens") ?? "1") ?? 1) ?? ScreenSpec()
    if let d = opt("--display-id").flatMap({ UInt32($0) }) { scr.displayID = d }
    if args.contains("--window") { cfg.windowed = true }
    if let r = opt("--manual") { cfg.screenAuto = false; cfg.resolution = r }
    if let f = opt("--fps") { if f == "auto" || f == "off" { cfg.fpsMode = f } else if let n = Int(f) { cfg.fpsMode = "fixed"; cfg.fpsCap = n } }
    if args.contains("--no-camera") { cfg.camera = false }
    if args.contains("--no-music") { cfg.musicOn = false }
    if let g = opt("--gain"), let d = Double(g) { cfg.musicGain = d }
    if let g = opt("--gmdls") { cfg.gmdls = g }
    if args.contains("--no-retina") { cfg.retina = false }
    if args.contains("--mouse-rel") { cfg.mouseRelative = true }
    if let v = opt("--vpn") { cfg.vpnOn = true; cfg.vpnRole = v; cfg.vpnHost = opt("--vpn-host") ?? "" }
    let ts: String? = opt("--ts-ip").map { $0 == "none" ? nil : $0 } ?? NetInfo.tailscale?.ip
    scr.count = max(scr.count, scr.index + 1)
    let p = Planner.plan(kind, cfg, screen: scr, tailscaleIP: ts)
    print("game: \(kind.rawValue)")
    print("screen: \(scr.summary)")
    print(p.dump, terminator: "")
    print("cmdline: cd \(p.cwd) && " + p.gameVars.keys.sorted().map { "\($0)=\(p.gameVars[$0]!)" }.joined(separator: " ") + " \(p.exe)")
    exit(0)
}

@main
struct EE4MacLauncherApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) var delegate
    @StateObject private var model = Model()

    init() {
        let args = CommandLine.arguments
        if Paths.env["EE_LAUNCHER_SNAPSHOT"] == nil, !args.contains("--migrate") { Paths.migrateLegacyDefaults() }   // alte Bundle-ID de.simongutjahr.ee4mac
        if args.contains("--dry-run") { dryRun(args) }
        if args.contains("--check-update") { UpdateCheck.cli(args) }
        if args.contains("--bugreport-test") { BugReport.cli() }
        if args.contains("--migrate") { print("migriert: \(Paths.migrateOldData()) defaults: \(Paths.migrateLegacyDefaults())"); exit(0) }
        if args.contains("--hung-test") { HungGame.cli(args) }
    }

    var body: some Scene {
        WindowGroup("EE4Mac") { ContentView(m: model) }
            .windowStyle(.hiddenTitleBar)
            .defaultSize(width: Theme.defaultSize.width, height: Theme.defaultSize.height)
            .windowResizability(.contentMinSize)
    }
}
