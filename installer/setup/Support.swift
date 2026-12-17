// Support.swift - Pfade, Kit-Ort, Hash-Listen, Systemprüfungen, Prozessstart (eigene Prozessgruppe)
import Foundation
import Darwin

/// Zweisprachig: Deutsch, wenn die bevorzugte Systemsprache Deutsch ist (EE_SETUP_UILANG=de|en überschreibt, für Tests)
let uiGerman: Bool = {
    if let o = ProcessInfo.processInfo.environment["EE_SETUP_UILANG"] { return o == "de" }
    return (Locale.preferredLanguages.first ?? "en").hasPrefix("de")
}()
func tr(_ de: String, _ en: String) -> String { uiGerman ? de : en }

enum Paths {
    static let env = ProcessInfo.processInfo.environment
    /// Demo-Modus (EE_SETUP_DEMO=1|clt): feste Beispielwerte statt Systemabfragen, für die Bilder der Anleitung (tools/make_guide_shots.sh)
    static let demo: String? = ProcessInfo.processInfo.environment["EE_SETUP_DEMO"]
    static let home = demo != nil ? URL(fileURLWithPath: "/Users/name") : FileManager.default.homeDirectoryForCurrentUser
    static let appName = "EE4Mac.app"
    static let gogURL = URL(string: "https://www.gog.com/game/empire_earth_gold_edition")!
    static let neoeeURL = URL(string: "https://www.neoee.net")!
    /// Standard-Ablage der vorbereiteten Spielordner (EmpireEarth, EmpireEarth-AoC)
    static var defaultGame: URL {
        if let g = env["EE_SETUP_GAME"], !g.isEmpty { return URL(fileURLWithPath: g) }
        return home.appendingPathComponent("Library/Application Support/EE4Mac/Spiel")
    }
    static var downloads: URL { URL(fileURLWithPath: env["EE_SETUP_DOWNLOADS"] ?? home.appendingPathComponent("Downloads").path) }
    static let logDir = home.appendingPathComponent("Library/Logs/EE4Mac")
    static let logFile = logDir.appendingPathComponent("setup.log")
    static let userData = home.appendingPathComponent("Library/Application Support/EE4Mac")

    /// Kit: Umgebungsvariable (Test) oder Contents/Resources/kit
    static var kit: URL {
        if let k = env["EE_SETUP_KIT"], !k.isEmpty { return URL(fileURLWithPath: k) }
        return URL(fileURLWithPath: (Bundle.main.resourcePath ?? ".") + "/kit")
    }
    static var buildScript: URL { kit.appendingPathComponent("build.sh") }
    static var prepareScript: URL { kit.appendingPathComponent("tools/prepare_game.sh") }
    static var innoextract: URL { kit.appendingPathComponent("bin/innoextract") }
    /// Testhilfe: anderes Zielverzeichnis erzwingen
    static var systemApplications: URL { URL(fileURLWithPath: env["EE_SETUP_APPS"] ?? "/Applications") }
    static var userApplications: URL { home.appendingPathComponent("Applications") }
}

// MARK: - Prüfung der Eingabedateien (kit/tools/prepare_game.sh --check)

enum InputState: Equatable { case none, checking, ok(String), bad(String) }

enum InputKind: String, CaseIterable { case gog, neoee, german }

/// Schnellprüfung einer Eingabe; läuft im Hintergrund. Antwort: "OK Text" oder "FEHLER Text".
func checkInput(_ kind: InputKind, _ url: URL) -> InputState {
    var e = ProcessInfo.processInfo.environment
    e["INNOEXTRACT"] = Paths.innoextract.path
    let p = Process(); p.executableURL = URL(fileURLWithPath: "/bin/bash")
    p.arguments = [Paths.prepareScript.path, "--check", kind.rawValue, url.path]
    p.environment = e
    let out = Pipe(); p.standardOutput = out; p.standardError = Pipe()
    do { try p.run() } catch { return .bad(tr("Prüfung konnte nicht gestartet werden.", "The check could not be started.")) }
    let data = out.fileHandleForReading.readDataToEndOfFile(); p.waitUntilExit()
    let t = (String(data: data, encoding: .utf8) ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
    let line = t.split(separator: "\n").last.map(String.init) ?? t
    if line.hasPrefix("OK ") { return .ok(localized(String(line.dropFirst(3)))) }
    if line.hasPrefix("FEHLER ") { return .bad(localized(String(line.dropFirst(7)))) }
    return .bad(tr("Unerwartete Antwort der Prüfung.", "Unexpected answer from the check."))
}

/// Die Meldungen des Skripts sind deutsch; für die englische Oberfläche die bekannten übersetzen.
func localized(_ de: String) -> String {
    if uiGerman {   // das Skript schreibt ASCII (ohne Umlaute)
        var t = de
        for (a, b) in [("geprueft", "geprüft"), ("Benoetigt", "Benötigt"), ("enthaelt", "enthält"), ("noetig", "nötig"), ("zugehoerigen", "zugehörigen")] { t = t.replacingOccurrences(of: a, with: b) }
        return t
    }
    let map: [(String, String)] = [
        ("installierter Ordner (Grundspiel + Zeitalter der Eroberungen)", "installed folder (base game + The Art of Conquest)"),
        ("GOG-Installer Empire Earth Gold Edition erkannt", "GOG installer for Empire Earth Gold Edition recognised"),
        ("NeoEE-Installer erkannt (Version wird beim Vorbereiten geprueft: 2.0.0.5)", "NeoEE installer recognised (version 2.0.0.5 is verified while preparing)"),
        ("German Patch erkannt", "German Patch recognised"),
        ("Das ist kein GOG-Installer (kein Inno-Setup-Programm).", "This is not a GOG installer (not an Inno Setup program)."),
        ("Das ist kein GOG-Installer (keine GOG-Spiel-ID gefunden).", "This is not a GOG installer (no GOG game ID found)."),
        ("Das ist nicht NeoEE_Setup.exe (Spieldateien fehlen). Bitte NeoEE_Setup.exe von neoee.net laden.", "This is not NeoEE_Setup.exe (game files missing). Please download NeoEE_Setup.exe from neoee.net."),
        ("Das ist kein Inno-Setup-Installer. Benoetigt wird NeoEE_Setup.exe von neoee.net.", "This is not an Inno Setup installer. You need NeoEE_Setup.exe from neoee.net."),
        ("Das ist kein Inno-Setup-Installer. Benoetigt wird EmpireEarth_GerPatchV2.exe.", "This is not an Inno Setup installer. You need EmpireEarth_GerPatchV2.exe."),
        ("Das ist nicht der German Patch V2 (EmpireEarth_GerPatchV2.exe).", "This is not the German Patch V2 (EmpireEarth_GerPatchV2.exe)."),
        ("Datei nicht gefunden.", "File not found."),
        ("Im Ordner fehlt der Unterordner 'Empire Earth' (installierter GOG-Ordner).", "The folder has no subfolder 'Empire Earth' (installed GOG folder)."),
        ("Der Ordner enthaelt 'Zeitalter der Eroberungen' nicht (Gold Edition noetig).", "The folder lacks 'The Art of Conquest' (Gold Edition required)."),
        ("Die zugehoerigen .bin-Dateien (setup_..-1.bin) fehlen neben dem Installer.", "The accompanying .bin files (setup_..-1.bin) are missing next to the installer."),
    ]
    for (a, b) in map where de == a { return b }
    if de.hasPrefix("Das ist ein GOG-Installer eines anderen Spiels") {
        return "This is a GOG installer for a different game. Required: Empire Earth Gold Edition (1207658777)."
    }
    return de
}

/// Dateinamen-Muster der drei Eingaben (Kleinschreibung, Präfix)
func namePrefix(_ kind: InputKind) -> String {
    switch kind {
    case .gog: return "setup_empire_earth_gold"
    case .neoee: return "neoee_setup"
    case .german: return "empireearth_gerpatch"
    }
}

/// Sucht die Datei zuerst in Downloads, Schreibtisch und Dokumenten, danach per Spotlight (mdfind nach Dateiname).
/// GOG: auch ein installierter Ordner "Empire Earth Gold" in ~/GOG Games / Applications. Neueste Datei zuerst.
func findInput(_ kind: InputKind) -> URL? {
    let fm = FileManager.default
    let prefix = namePrefix(kind)
    func mod(_ u: URL) -> Date { (try? fm.attributesOfItem(atPath: u.path)[.modificationDate] as? Date) ?? .distantPast }
    var hits: [URL] = []
    let home = Paths.home
    let dirs = [Paths.downloads, home.appendingPathComponent("Desktop"), home.appendingPathComponent("Documents")]
    for d in dirs {
        guard let names = try? fm.contentsOfDirectory(atPath: d.path) else { continue }
        for n in names where n.lowercased().hasPrefix(prefix) && n.lowercased().hasSuffix(".exe") { hits.append(d.appendingPathComponent(n)) }
    }
    if hits.isEmpty, Paths.env["EE_SETUP_NOSPOTLIGHT"] != "1" {
        let (_, out) = Sys.run("/usr/bin/mdfind", ["-onlyin", home.path, "kMDItemFSName == '\(prefix)*.exe'c"])
        for l in out.split(separator: "\n") {
            let u = URL(fileURLWithPath: String(l))
            if !u.path.contains("/Library/") && !u.path.contains("/.Trash/") && fm.fileExists(atPath: u.path) { hits.append(u) }
        }
    }
    return hits.sorted { mod($0) > mod($1) }.first
}

/// Ordnet eine abgelegte Datei einer Eingabe zu: erst nach Namen, sonst (Ordner = GOG) durch Probieren der Prüfungen.
func classifyDropped(_ u: URL) -> InputKind? {
    var isDir: ObjCBool = false
    FileManager.default.fileExists(atPath: u.path, isDirectory: &isDir)
    if isDir.boolValue { return .gog }
    let n = u.lastPathComponent.lowercased()
    for k in [InputKind.gog, .neoee, .german] where n.hasPrefix(namePrefix(k)) { return k }
    for k in [InputKind.neoee, .german, .gog] { if case .ok = checkInput(k, u) { return k } }
    return nil
}

// MARK: - Systemprüfung

enum Level { case ok, warn, fail, pending }

struct Req: Identifiable {
    let id: String
    let title: String
    var level: Level
    var detail: String
}

enum Sys {
    static var isAppleSilicon: Bool {
        var v: Int32 = 0; var n = MemoryLayout<Int32>.size
        return sysctlbyname("hw.optional.arm64", &v, &n, nil, 0) == 0 && v == 1
    }
    static var ramGB: Double { Double(ProcessInfo.processInfo.physicalMemory) / 1_073_741_824 }
    static func freeGB(at url: URL) -> Double {
        let keys: Set<URLResourceKey> = [.volumeAvailableCapacityForImportantUsageKey]
        if let v = try? url.resourceValues(forKeys: keys), let c = v.volumeAvailableCapacityForImportantUsage {
            return Double(c) / 1_073_741_824
        }
        return 0
    }
    @discardableResult
    static func run(_ path: String, _ args: [String]) -> (Int32, String) {
        let p = Process(); p.executableURL = URL(fileURLWithPath: path); p.arguments = args
        let out = Pipe(); p.standardOutput = out; p.standardError = Pipe()
        do { try p.run() } catch { return (-1, "") }
        let data = out.fileHandleForReading.readDataToEndOfFile()
        p.waitUntilExit()
        return (p.terminationStatus, String(data: data, encoding: .utf8) ?? "")
    }
    static var commandLineToolsOK: Bool {
        let (s1, o1) = run("/usr/bin/xcode-select", ["-p"])
        guard s1 == 0, !o1.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty else { return false }
        let (s2, _) = run("/usr/bin/xcrun", ["--find", "clang"])
        return s2 == 0
    }
    static func ago(_ s: TimeInterval) -> String {
        let t = Int(s.rounded())
        if t >= 3600 { return String(format: "%d:%02d:%02d h", t / 3600, (t / 60) % 60, t % 60) }
        return String(format: "%d:%02d min", t / 60, t % 60)
    }
    static func rough(_ s: TimeInterval) -> String {
        let m = Int((s / 60).rounded(.up))
        if m < 1 { return tr("weniger als eine Minute", "less than a minute") }
        if m == 1 { return tr("etwa 1 Minute", "about 1 minute") }
        return tr("etwa \(m) Minuten", "about \(m) minutes")
    }
}

// MARK: - Prozess in eigener Prozessgruppe (zum sauberen Abbrechen samt Kindern)

final class GroupProcess {
    private(set) var pid: pid_t = 0
    private var readFD: Int32 = -1
    var onOutput: ((String) -> Void)?
    var onExit: ((Int32) -> Void)?

    func start(_ exe: String, args: [String], env: [String: String]) throws {
        var fds: [Int32] = [0, 0]
        guard pipe(&fds) == 0 else { throw NSError(domain: "pipe", code: Int(errno)) }
        var fa: posix_spawn_file_actions_t? = nil
        posix_spawn_file_actions_init(&fa)
        posix_spawn_file_actions_adddup2(&fa, fds[1], 1)
        posix_spawn_file_actions_adddup2(&fa, fds[1], 2)
        posix_spawn_file_actions_addclose(&fa, fds[0])
        posix_spawn_file_actions_addclose(&fa, fds[1])
        posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0)
        var at: posix_spawnattr_t? = nil
        posix_spawnattr_init(&at)
        posix_spawnattr_setflags(&at, Int16(POSIX_SPAWN_SETPGROUP))
        posix_spawnattr_setpgroup(&at, 0)
        let argv = ([exe] + args).map { strdup($0) } + [nil]
        let envp = env.map { strdup("\($0.key)=\($0.value)") } + [nil]
        defer { argv.forEach { free($0) }; envp.forEach { free($0) } }
        var p: pid_t = 0
        let rc = posix_spawn(&p, exe, &fa, &at, argv, envp)
        posix_spawn_file_actions_destroy(&fa); posix_spawnattr_destroy(&at)
        close(fds[1])
        guard rc == 0 else { close(fds[0]); throw NSError(domain: "spawn", code: Int(rc)) }
        pid = p; readFD = fds[0]
        let fd = readFD
        let drained = DispatchSemaphore(value: 0)
        // Warten auf das Prozessende unabhängig von der Pipe (Hintergrundkinder halten sie evtl. offen)
        Thread.detachNewThread { [weak self] in
            var status: Int32 = 0
            waitpid(p, &status, 0)
            _ = drained.wait(timeout: .now() + 1.5)
            killpg(p, SIGKILL)   // übrig gebliebene Kinder aufräumen
            let code: Int32 = (status & 0x7f) == 0 ? (status >> 8) & 0xff : 128 + (status & 0x7f)
            self?.onExit?(code)
        }
        Thread.detachNewThread { [weak self] in
            var buf = [UInt8](repeating: 0, count: 65536)
            var pending = Data()
            while true {
                let n = read(fd, &buf, buf.count)
                if n <= 0 { break }
                pending.append(buf, count: n)
                // nur vollständige UTF-8-Zeilen weitergeben
                while let nl = pending.firstIndex(of: 10) {
                    let line = pending[pending.startIndex..<nl]
                    pending.removeSubrange(pending.startIndex...nl)
                    self?.onOutput?(String(decoding: line, as: UTF8.self))
                }
            }
            if !pending.isEmpty { self?.onOutput?(String(decoding: pending, as: UTF8.self)) }
            close(fd)
            drained.signal()
        }
    }

    /// Ganze Prozessgruppe beenden: erst SIGTERM, nach 4 s SIGKILL
    func terminateGroup() {
        guard pid > 0 else { return }
        let g = pid
        killpg(g, SIGTERM)
        DispatchQueue.global().asyncAfter(deadline: .now() + 4) { killpg(g, SIGKILL) }
    }
}
