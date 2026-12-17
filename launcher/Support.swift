// Support.swift - Pfade, Einstellungen (UserDefaults), Bildschirm, Farben.
import SwiftUI
import AppKit

enum GameKind: String, CaseIterable, Identifiable {
    case ee, aoc
    var id: String { rawValue }
    var titleKey: String { self == .ee ? "game.ee" : "game.aoc" }
    var subKey: String { self == .ee ? "game.ee.sub" : "game.aoc.sub" }
    var binary: String { self == .ee ? "ee" : "eeaoc" }              // Programmname (Contents/MacOS bzw. build/)
    var gameDir: String { self == .ee ? "EmpireEarth" : "EmpireEarth-AoC" }
    var resDir: String { self == .ee ? "ee" : "aoc" }                // Contents/Resources/<ee|aoc> = EE_BUILD
    var userDir: String { self == .ee ? "EE4Mac/ee" : "EE4Mac/aoc" }     // unter ~/Library/Application Support
    var oldUserDir: String { self == .ee ? "ee-recomp" : "ee-recomp-aoc" }   // vor EE4Mac (einmalige Migration)
    var logName: String { self == .ee ? "ee" : "aoc" }                       // ~/Library/Logs/EE4Mac/<ee|aoc>.log
    var symbol: String { self == .ee ? "globe.europe.africa.fill" : "flag.2.crossed.fill" }
}

enum Paths {
    static let env = ProcessInfo.processInfo.environment
    static let home = NSHomeDirectory()
    static var exeDir: String { ((Bundle.main.executablePath ?? CommandLine.arguments[0]) as NSString).deletingLastPathComponent }
    /// App-Bundle mit den Spielprogrammen (Contents/MacOS/ee) oder nil (Entwicklerstand)
    static var bundleContents: String? {
        let c = (exeDir as NSString).deletingLastPathComponent
        return exeDir.hasSuffix("/Contents/MacOS") && FileManager.default.isExecutableFile(atPath: exeDir + "/ee") ? c : nil
    }
    static var resources: String { env["EE_LAUNCHER_RES"] ?? (bundleContents.map { $0 + "/Resources" } ?? "") }
    /// Entwicklerstand: Checkout, in dem build/ee liegt (EE_LAUNCHER_ROOT, sonst der Ordner über build/)
    static var devRoot: String {
        if let r = env["EE_LAUNCHER_ROOT"], !r.isEmpty { return r }
        return exeDir.hasSuffix("/build") ? (exeDir as NSString).deletingLastPathComponent : home + "/Dev/ee-recomp"
    }
    /// Ordner mit EmpireEarth/ und EmpireEarth-AoC/ (vom Setup in Resources/game-path geschrieben), sonst ~/Games
    static var gameBase: String {
        if let b = env["EE_LAUNCHER_GAMEBASE"], !b.isEmpty { return b }
        if let s = try? String(contentsOfFile: resources + "/game-path", encoding: .utf8),
           let l = s.split(whereSeparator: \.isNewline).first, !l.isEmpty { return String(l) }
        let std = home + "/Library/Application Support/EE4Mac/Spiel"
        if FileManager.default.fileExists(atPath: std + "/EmpireEarth") || bundleContents != nil { return std }
        return home + "/Games"
    }
    static var logs: String { env["EE_LOGDIR"].flatMap { $0.isEmpty ? nil : $0 } ?? home + "/Library/Logs/EE4Mac" }
    static func logFile(_ k: GameKind) -> String { logs + "/" + k.logName + ".log" }
    static func userDir(_ k: GameKind) -> String {
        if let u = env["EE_USER"], !u.isEmpty { return u }
        return home + "/Library/Application Support/" + k.userDir
    }
    /// Einmalig beim ersten Start: Spielstände/Einstellungen aus ee-recomp / ee-recomp-aoc nach EE4Mac/ee bzw. /aoc kopieren
    /// (die Originale bleiben). Marker: Zielordner existiert. Gibt die kopierten Ordner zurück.
    @discardableResult
    static func migrateOldData() -> [String] {
        let fm = FileManager.default
        let base = env["EE_MIGRATE_BASE"].flatMap { $0.isEmpty ? nil : $0 } ?? home + "/Library/Application Support"
        var done: [String] = []
        for k in GameKind.allCases {
            let old = base + "/" + k.oldUserDir, new = base + "/" + k.userDir
            guard fm.fileExists(atPath: old), !fm.fileExists(atPath: new) else { continue }
            try? fm.createDirectory(atPath: (new as NSString).deletingLastPathComponent, withIntermediateDirectories: true)
            do { try fm.copyItem(atPath: old, toPath: new); done.append(k.rawValue) } catch { try? fm.removeItem(atPath: new) }
        }
        // gm.dls des Nutzers (frühere Fassung legte sie neben die Spielstände)
        let og = base + "/ee-recomp/gm.dls", ng = base + "/EE4Mac/gm.dls"
        if fm.fileExists(atPath: og), !fm.fileExists(atPath: ng) { try? fm.copyItem(atPath: og, toPath: ng) }
        return done
    }
    static var appVersion: String { env["EE4MAC_FAKE_VERSION"] ?? Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "dev" }
    static var versionText: String { "EE4Mac " + appVersion }
    static let repo = "sgitaize/EE4Mac"
    static let projectURL = "https://github.com/sgitaize/EE4Mac"
    /// Frühere Bundle-ID (bis vor dem ersten öffentlichen Release); ihre gespeicherten Einstellungen werden übernommen.
    static let legacyDefaultsDomain = "de.simongutjahr.ee4mac"
    /// Einmalig: Einstellungen aus der alten UserDefaults-Domain in die aktuelle kopieren, Schlüssel für Schlüssel und nur, was in der
    /// neuen Domain noch fehlt (die alte Domain bleibt unverändert). Gibt die Zahl der kopierten Schlüssel zurück.
    /// EE4MAC_LEGACY_DOMAIN überschreibt die alte Domain (Test).
    @discardableResult
    static func migrateLegacyDefaults() -> Int {
        let dom = env["EE4MAC_LEGACY_DOMAIN"].flatMap { $0.isEmpty ? nil : $0 } ?? legacyDefaultsDomain
        let ud = UserDefaults.standard
        guard Bundle.main.bundleIdentifier != dom, let old = ud.persistentDomain(forName: dom) else { return 0 }
        var n = 0
        for (k, v) in old where k.hasPrefix("ee4mac.") && ud.object(forKey: k) == nil { ud.set(v, forKey: k); n += 1 }
        return n
    }
    static var cache: String { home + "/Library/Caches/EE4Mac" }
}

// MARK: Bildschirm

/// Ein Bildschirm, wie der Launcher ihn sieht (für den Trockenlauf frei vorgebbar)
struct ScreenSpec: Equatable {
    var index = 0, count = 1
    var displayID: UInt32 = 0          // CGDirectDisplayID (NSScreenNumber), 0 = unbekannt (Trockenlauf)
    var wPt = 1440, hPt = 900          // Punkte
    var scale = 2                      // Retina-Faktor
    var hz = 60
    var wPx: Int { wPt * scale }
    var hPx: Int { hPt * scale }
    var summary: String { L("scr.info", index + 1, count, wPt, hPt, wPx, hPx, scale, hz) }

    /// "WxH@S:HZ" (Punkte, Faktor, Hz), z. B. 1280x832@2:120
    static func parse(_ s: String, index: Int = 0, count: Int = 1) -> ScreenSpec? {
        let a = s.split(separator: "@", maxSplits: 1).map(String.init)
        let wh = a[0].lowercased().split(separator: "x").compactMap { Int($0) }
        guard wh.count == 2 else { return nil }
        var r = ScreenSpec(index: index, count: count, wPt: wh[0], hPt: wh[1], scale: 1, hz: 60)
        if a.count == 2 {
            let b = a[1].split(separator: ":").map(String.init)
            if let sc = Int(b[0]) { r.scale = max(1, sc) }
            if b.count > 1, let hz = Int(b[1]) { r.hz = hz }
        }
        return r
    }
    static func of(_ s: NSScreen?, in all: [NSScreen] = NSScreen.screens) -> ScreenSpec {
        guard let s = s ?? NSScreen.main ?? all.first else { return ScreenSpec() }
        let id = (s.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber)?.uint32Value ?? 0
        return ScreenSpec(index: all.firstIndex(of: s) ?? 0, count: max(all.count, 1), displayID: id, wPt: Int(s.frame.width), hPt: Int(s.frame.height),
                          scale: Int(s.backingScaleFactor.rounded()), hz: max(s.maximumFramesPerSecond, 30))
    }
}

// MARK: Einstellungen

struct Settings: Codable, Equatable {
    var screenAuto = true
    var windowed = false
    var resolution = "1920x1080"
    var fpsMode = "auto"            // auto | fixed | off
    var fpsCap = 60
    var camera = true
    var mouseRelative = false
    var retina = true
    var musicOn = true
    var musicGain = 1.0
    var gmdls = ""                  // leer = Standard (macOS-GS-Instrumente)
    var vpnOn = false               // Multiplayer über Tailscale/VPN (sonst LAN-Standard)
    var vpnRole = "host"            // host | join
    var vpnHost = ""                // Beitreten: Tailscale-Adresse des Spielleiters (IPv4)
    var autoUpdateCheck = true      // beim Start still nach Updates suchen (höchstens 1x pro 24 h)
    var lastUpdateCheck = 0.0       // Zeitstempel der letzten erfolgreichen Prüfung (Sekunden seit 1970)
    var updateChannel = "stable"    // stable | beta (Beta: auch Vorabversionen anbieten)

    init() {}
    /// Tolerant: ältere gespeicherte Einstellungen ohne die neuen Felder bleiben gültig.
    init(from d: Decoder) throws {
        let c = try d.container(keyedBy: CodingKeys.self)
        func get<T: Decodable>(_ k: CodingKeys, _ def: T) -> T { (try? c.decodeIfPresent(T.self, forKey: k)) ?? def }
        let z = Settings()
        screenAuto = get(.screenAuto, z.screenAuto); windowed = get(.windowed, z.windowed); resolution = get(.resolution, z.resolution)
        fpsMode = get(.fpsMode, z.fpsMode); fpsCap = get(.fpsCap, z.fpsCap); camera = get(.camera, z.camera)
        mouseRelative = get(.mouseRelative, z.mouseRelative); retina = get(.retina, z.retina); musicOn = get(.musicOn, z.musicOn)
        musicGain = get(.musicGain, z.musicGain); gmdls = get(.gmdls, z.gmdls)
        vpnOn = get(.vpnOn, z.vpnOn); vpnRole = get(.vpnRole, z.vpnRole); vpnHost = get(.vpnHost, z.vpnHost)
        autoUpdateCheck = get(.autoUpdateCheck, z.autoUpdateCheck); lastUpdateCheck = get(.lastUpdateCheck, z.lastUpdateCheck)
        updateChannel = get(.updateChannel, z.updateChannel)
    }

    static let key = "ee4mac.settings"
    static func load() -> Settings {
        guard let d = UserDefaults.standard.data(forKey: key), let s = try? JSONDecoder().decode(Settings.self, from: d) else { return Settings() }
        return s
    }
    func save() { if let d = try? JSONEncoder().encode(self) { UserDefaults.standard.set(d, forKey: Settings.key) } }
}

// MARK: Farben

enum Theme {
    static let bg = Color(hex: 0x15171B), side = Color(hex: 0x1B1E23), card = Color(hex: 0x20242A), line = Color(hex: 0x30353D)
    static let text = Color(hex: 0xECEFF3), dim = Color(hex: 0xA3ABB6), faint = Color(hex: 0x6D7580)
    static let accent = Color(hex: 0x4FA3E0), accentLo = Color(hex: 0x2F6FA8), green = Color(hex: 0x4CC38A), red = Color(hex: 0xE5564F), amber = Color(hex: 0xE3B341)
    static let defaultSize = CGSize(width: 900, height: 640)
}
extension Color {
    init(hex: UInt32) {
        self.init(red: Double((hex >> 16) & 0xFF) / 255, green: Double((hex >> 8) & 0xFF) / 255, blue: Double(hex & 0xFF) / 255)
    }
}
