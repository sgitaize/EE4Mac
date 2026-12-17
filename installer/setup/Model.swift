// Model.swift - Zustand und Ablauf des Assistenten
import SwiftUI
import AppKit

enum Page: Int, CaseIterable {
    case welcome, game, requirements, target, build, done
    var title: String {
        switch self {
        case .welcome: return tr("Willkommen", "Welcome")
        case .game: return tr("Spieldateien", "Game files")
        case .requirements: return tr("Voraussetzungen", "Requirements")
        case .target: return tr("Ziel", "Target")
        case .build: return tr("Bauen", "Build")
        case .done: return tr("Fertig", "Done")
        }
    }
}

enum BuildState: Equatable { case idle, running, failed(String), cancelled, done(String) }

@MainActor
final class Model: ObservableObject {
    @Published var page: Page = .welcome

    // Quellen ("bring your own game")
    @Published var gog: URL?
    @Published var gogState: InputState = .none
    @Published var neoee: URL?
    @Published var neoeeState: InputState = .none
    @Published var german: URL?
    @Published var germanState: InputState = .none
    @Published var lang = uiGerman ? "de" : "en"
    @Published var searching = false
    @Published var dropNote: String?
    @Published var gameDir: URL = Paths.defaultGame

    // Voraussetzungen
    @Published var reqs: [Req] = []
    @Published var waitingForCLT = false
    private var cltTimer: Timer?

    // Ziel
    @Published var useUserApps = false
    @Published var existingApp = false

    // Bauen
    @Published var state: BuildState = .idle
    @Published var stepText = tr("Vorbereitung", "Preparing")
    @Published var stepIndex = 0
    @Published var stepCount = 0
    @Published var percent: Double = 0
    @Published var elapsed: TimeInterval = 0
    @Published var logLines: [String] = []
    @Published var showLog = false
    private var proc: GroupProcess?
    private var startTime = Date()
    private var tick: Timer?
    private var activity: NSObjectProtocol?
    private var logHandle: FileHandle?
    private var pendingLines: [String] = []
    private var flushTimer: Timer?
    private var cancelRequested = false
    private var sawError: String?
    private var sawDone: String?

    init() {
        let env = Paths.env
        if let l = env["EE_SETUP_LANG"], l == "de" || l == "en" { lang = l }
        useUserApps = !FileManager.default.isWritableFile(atPath: Paths.systemApplications.path)
        if Paths.demo != nil {   // Beispielwerte für die Anleitungsbilder
            gog = Paths.downloads.appendingPathComponent("setup_empire_earth_gold_2.0.0.2974_gog_v3_(78415).exe")
            gogState = .ok(tr("GOG-Installer Empire Earth Gold Edition erkannt", "GOG installer for Empire Earth Gold Edition recognised"))
            neoee = Paths.downloads.appendingPathComponent("NeoEE_Setup.exe")
            neoeeState = .ok(tr("NeoEE-Installer erkannt (Version wird beim Vorbereiten geprüft: 2.0.0.5)", "NeoEE installer recognised (version 2.0.0.5 is verified while preparing)"))
            if Paths.demo != "nopatch" {
                german = Paths.downloads.appendingPathComponent("EmpireEarth_GerPatchV2.exe")
                germanState = .ok(tr("German Patch erkannt", "German Patch recognised"))
            }
            useUserApps = true
            state = .idle
            return
        }
        // Vorbelegung: Eingaben aus der Umgebung (Test), sonst automatische Suche (Downloads, Schreibtisch, Spotlight)
        if let g = env["EE_SETUP_GOG"] { setInput(.gog, URL(fileURLWithPath: g)) }
        if let n = env["EE_SETUP_NEOEE"] { setInput(.neoee, URL(fileURLWithPath: n)) }
        if let p = env["EE_SETUP_GER"] { setInput(.german, URL(fileURLWithPath: p)) }
        autoFind()
    }

    /// Fehlende Eingaben im Hintergrund suchen und vorschlagen (nur wo noch nichts gewählt ist)
    func autoFind() {
        guard Paths.env["EE_SETUP_NOFIND"] != "1" else { return }
        let want = InputKind.allCases.filter { k in
            switch k { case .gog: return gog == nil; case .neoee: return neoee == nil; case .german: return german == nil }
        }
        guard !want.isEmpty else { return }
        searching = true
        Task.detached(priority: .userInitiated) { [weak self] in
            var found: [(InputKind, URL)] = []
            for k in want { if let u = findInput(k) { found.append((k, u)) } }
            await MainActor.run {
                guard let self else { return }
                for (k, u) in found {
                    switch k {
                    case .gog: if self.gog == nil { self.setInput(k, u) }
                    case .neoee: if self.neoee == nil { self.setInput(k, u) }
                    case .german: if self.german == nil { self.setInput(k, u) }
                    }
                }
                self.searching = false
            }
        }
    }

    /// Abgelegte Dateien (Drag & Drop) zuordnen
    func handleDrop(_ urls: [URL], as forced: InputKind? = nil) {
        Task.detached(priority: .userInitiated) { [weak self] in
            var res: [(InputKind, URL)] = []
            var unknown = false
            for u in urls {
                if let k = forced ?? classifyDropped(u) { res.append((k, u)) } else { unknown = true }
            }
            await MainActor.run {
                for (k, u) in res { self?.setInput(k, u) }
                if unknown { self?.dropNote = tr("Diese Datei wurde nicht erkannt (weder GOG-Installer, NeoEE_Setup.exe noch German Patch).", "That file was not recognised (neither GOG installer, NeoEE_Setup.exe nor German Patch).") }
                else { self?.dropNote = nil }
            }
        }
    }

    var kitProblem: String? {
        let fm = FileManager.default
        if !fm.fileExists(atPath: Paths.buildScript.path) {
            return tr("Das Build-Kit fehlt (\(Paths.buildScript.path)). Bitte den Installer neu installieren.", "The build kit is missing (\(Paths.buildScript.path)). Please reinstall the installer.")
        }
        if !fm.isExecutableFile(atPath: Paths.innoextract.path) || !fm.fileExists(atPath: Paths.prepareScript.path) {
            return tr("Im Build-Kit fehlen innoextract/prepare_game.sh. Bitte den Installer neu installieren.", "The build kit lacks innoextract/prepare_game.sh. Please reinstall the installer.")
        }
        return nil
    }

    // MARK: Navigation
    var canGoNext: Bool {
        switch page {
        case .welcome: return kitProblem == nil
        case .game: return gameReady
        case .requirements: return !reqs.isEmpty && !reqs.contains { $0.level == .fail || $0.level == .pending }
        case .target: return true
        default: return false
        }
    }
    func next() {
        guard canGoNext, let n = Page(rawValue: page.rawValue + 1) else { return }
        goTo(n)
    }
    func goTo(_ n: Page) {
        page = n
        if n == .requirements { refreshRequirements() }
        if n == .target { refreshExisting() }
        if n == .build { startBuild() }
    }
    func back() {
        guard state != .running, page.rawValue > 0, let p = Page(rawValue: page.rawValue - 1) else { return }
        if page == .build { state = .idle }
        page = p
    }

    // MARK: Quellen
    func choose(_ kind: InputKind) {
        let p = NSOpenPanel()
        p.canChooseDirectories = kind == .gog; p.canChooseFiles = true; p.allowsMultipleSelection = false
        switch kind {
        case .gog:
            p.message = tr("GOG-Installer „setup_empire_earth_gold_….exe“ oder den installierten GOG-Ordner wählen", "Choose the GOG installer “setup_empire_earth_gold_….exe” or the installed GOG folder")
        case .neoee: p.message = tr("NeoEE_Setup.exe wählen (von neoee.net)", "Choose NeoEE_Setup.exe (from neoee.net)")
        case .german: p.message = tr("EmpireEarth_GerPatchV2.exe wählen", "Choose EmpireEarth_GerPatchV2.exe")
        }
        p.prompt = tr("Wählen", "Choose")
        p.directoryURL = Paths.downloads
        if p.runModal() == .OK, let u = p.url { setInput(kind, u) }
    }
    func clear(_ kind: InputKind) {
        switch kind {
        case .gog: gog = nil; gogState = .none
        case .neoee: neoee = nil; neoeeState = .none
        case .german: german = nil; germanState = .none
        }
    }
    func setInput(_ kind: InputKind, _ url: URL) {
        switch kind {
        case .gog: gog = url; gogState = .checking
        case .neoee: neoee = url; neoeeState = .checking
        case .german: german = url; germanState = .checking
        }
        Task.detached(priority: .userInitiated) { [weak self] in
            let st = checkInput(kind, url)
            await MainActor.run {
                guard let self else { return }
                switch kind {
                case .gog: if self.gog == url { self.gogState = st }
                case .neoee: if self.neoee == url { self.neoeeState = st }
                case .german: if self.german == url { self.germanState = st }
                }
            }
        }
    }
    func chooseGameDir() {
        let p = NSOpenPanel()
        p.canChooseDirectories = true; p.canChooseFiles = false; p.canCreateDirectories = true; p.allowsMultipleSelection = false
        p.message = tr("Ordner für die vorbereiteten Spieldateien wählen", "Choose a folder for the prepared game files")
        p.prompt = tr("Wählen", "Choose")
        if p.runModal() == .OK, let u = p.url { gameDir = ["Spiel", "Game"].contains(u.lastPathComponent) ? u : u.appendingPathComponent("Spiel") }
    }

    var germanWanted: Bool { lang == "de" && german != nil }
    var gameReady: Bool {
        guard case .ok = gogState, case .ok = neoeeState else { return false }
        if germanWanted { if case .ok = germanState { return true } else { return false } }
        return true
    }

    // MARK: Voraussetzungen
    func refreshRequirements() {
        if let d = Paths.demo {
            reqs = [
                Req(id: "arch", title: tr("Apple Silicon und macOS 14 oder neuer", "Apple Silicon and macOS 14 or later"), level: .ok, detail: "Apple Silicon, macOS 15.2"),
                Req(id: "ram", title: tr("Arbeitsspeicher", "Memory"), level: .ok, detail: tr("16 GB – ausreichend", "16 GB – sufficient")),
                Req(id: "disk", title: tr("Freier Speicherplatz (mind. 10 GB)", "Free disk space (at least 10 GB)"), level: .ok, detail: tr("142,3 GB frei", "142.3 GB free")),
                Req(id: "clt", title: "Xcode Command Line Tools", level: d == "clt" ? .fail : .ok,
                    detail: d == "clt" ? tr("Nicht installiert. Sie werden zum Übersetzen der App gebraucht (rund 1 GB, kostenlos von Apple).", "Not installed. They are needed to compile the app (about 1 GB, free from Apple).") : tr("Installiert", "Installed")),
            ]
            return
        }
        reqs = [
            Req(id: "arch", title: tr("Apple Silicon und macOS 14 oder neuer", "Apple Silicon and macOS 14 or later"), level: .pending, detail: tr("Wird geprüft …", "Checking …")),
            Req(id: "ram", title: tr("Arbeitsspeicher", "Memory"), level: .pending, detail: "Wird geprüft …"),
            Req(id: "disk", title: tr("Freier Speicherplatz (mind. 10 GB)", "Free disk space (at least 10 GB)"), level: .pending, detail: "Wird geprüft …"),
            Req(id: "clt", title: "Xcode Command Line Tools", level: .pending, detail: "Wird geprüft …"),
        ]
        Task.detached { [weak self] in
            let v = ProcessInfo.processInfo.operatingSystemVersion
            let osOK = v.majorVersion >= 14
            let arch = Sys.isAppleSilicon
            let ram = Sys.ramGB
            let free = Sys.freeGB(at: Paths.home)
            let clt = Sys.commandLineToolsOK
            await MainActor.run {
                guard let self else { return }
                let osText = "macOS \(v.majorVersion).\(v.minorVersion)"
                self.setReq("arch", arch && osOK ? .ok : .fail,
                    arch ? (osOK ? "Apple Silicon, \(osText)" : tr("\(osText) ist zu alt – benötigt wird macOS 14 oder neuer.", "\(osText) is too old – macOS 14 or later is required."))
                         : tr("Dieser Mac hat keinen Apple-Silicon-Prozessor. Die App läuft nur auf M1 und neuer.", "This Mac has no Apple Silicon processor. The app needs an M1 or later."))
                let r = String(format: "%.0f GB", ram.rounded())
                if ram >= 15.5 { self.setReq("ram", .ok, tr("\(r) – ausreichend", "\(r) – sufficient")) }
                else if ram >= 7.5 { self.setReq("ram", .warn, tr("\(r) – es geht, aber das Bauen braucht mehrere GB und dauert dann länger. Andere Programme besser schließen.", "\(r) – works, but building needs several GB and takes longer. Better close other programs.")) }
                else { self.setReq("ram", .fail, tr("\(r) – zu wenig. Das Bauen benötigt mindestens 8 GB.", "\(r) – too little. Building needs at least 8 GB.")) }
                let f = String(format: tr("%.1f GB frei", "%.1f GB free"), free)
                self.setReq("disk", free >= 10 ? .ok : .fail, free >= 10 ? f : tr("\(f) – bitte mindestens 10 GB freigeben.", "\(f) – please free at least 10 GB."))
                self.applyCLT(clt)
            }
        }
    }
    private func setReq(_ id: String, _ l: Level, _ d: String) {
        if let i = reqs.firstIndex(where: { $0.id == id }) { reqs[i].level = l; reqs[i].detail = d }
    }
    private func applyCLT(_ ok: Bool) {
        if ok {
            setReq("clt", .ok, tr("Installiert", "Installed"))
            cltTimer?.invalidate(); cltTimer = nil; waitingForCLT = false
        } else {
            setReq("clt", .fail, waitingForCLT
                ? tr("Installation läuft – dieses Fenster prüft alle 5 Sekunden, ob sie fertig ist.", "Installing – this window checks every 5 seconds whether it has finished.")
                : tr("Nicht installiert. Sie werden zum Übersetzen der App gebraucht (rund 1 GB, kostenlos von Apple).", "Not installed. They are needed to compile the app (about 1 GB, free from Apple)."))
        }
    }
    var cltMissing: Bool { reqs.first(where: { $0.id == "clt" })?.level == .fail }

    func installCLT() {
        Task.detached { _ = Sys.run("/usr/bin/xcode-select", ["--install"]) }
        waitingForCLT = true
        applyCLT(false)
        cltTimer?.invalidate()
        cltTimer = Timer.scheduledTimer(withTimeInterval: 5, repeats: true) { [weak self] _ in
            Task.detached {
                let ok = Sys.commandLineToolsOK
                await MainActor.run { self?.applyCLT(ok) }
            }
        }
    }

    // MARK: Ziel
    var targetDir: URL {
        useUserApps ? Paths.userApplications : Paths.systemApplications
    }
    var systemAppsWritable: Bool { FileManager.default.isWritableFile(atPath: Paths.systemApplications.path) }
    var targetApp: URL { targetDir.appendingPathComponent(Paths.appName) }
    func refreshExisting() { existingApp = FileManager.default.fileExists(atPath: targetApp.path) }

    // MARK: Bauen
    func startBuild() {
        if Paths.demo != nil {
            state = .running; percent = 47; stepIndex = 5; stepCount = 8; elapsed = 612
            stepText = tr("Grundspiel kompilieren (ca. 5–20 min, 8 parallel)", "Compiling the base game (about 5–20 min, 8 in parallel)")
            logLines = ["▸ STEP 3/8 Grundspiel übersetzen (Lift, ca. 4–10 min)", "▸ STEP 4/8 Zeitalter der Eroberungen übersetzen (Lift, ca. 2–6 min)",
                        "▸ STEP 5/8 Grundspiel kompilieren (ca. 5–20 min, 8 parallel)", "cc -c recomp_0412.c", "cc -c recomp_0413.c", "cc -c recomp_0414.c"]
            return
        }
        let game = gameDir
        state = .running; cancelRequested = false; sawError = nil; sawDone = nil
        logLines = []; pendingLines = []; percent = 0; stepIndex = 0; stepCount = 0
        stepText = tr("Vorbereitung", "Preparing"); elapsed = 0; startTime = Date()
        try? FileManager.default.createDirectory(at: Paths.logDir, withIntermediateDirectories: true)
        if !FileManager.default.fileExists(atPath: Paths.logFile.path) {
            FileManager.default.createFile(atPath: Paths.logFile.path, contents: nil)
        }
        logHandle = try? FileHandle(forWritingTo: Paths.logFile)
        _ = try? logHandle?.seekToEnd()
        writeLog("=== Setup gestartet \(Date()) – GOG: \(gog?.path ?? "-"), NeoEE: \(neoee?.path ?? "-"), Sprache: \(lang), German Patch: \(germanWanted ? (german?.path ?? "-") : "-"), Spielordner: \(game.path) → \(targetApp.path)")
        try? FileManager.default.createDirectory(at: targetDir, withIntermediateDirectories: true)

        activity = ProcessInfo.processInfo.beginActivity(
            options: [.idleSystemSleepDisabled, .suddenTerminationDisabled, .userInitiated],
            reason: "EE4Mac wird gebaut")
        tick = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [weak self] _ in
            Task { @MainActor in guard let s = self else { return }; s.elapsed = Date().timeIntervalSince(s.startTime) }
        }
        flushTimer = Timer.scheduledTimer(withTimeInterval: 0.25, repeats: true) { [weak self] _ in
            Task { @MainActor in self?.flushLines() }
        }
        let p = GroupProcess()
        p.onOutput = { [weak self] line in DispatchQueue.main.async { MainActor.assumeIsolated { self?.handle(line) } } }
        p.onExit = { [weak self] code in DispatchQueue.main.async { MainActor.assumeIsolated { self?.finished(code) } } }
        proc = p
        var env = ProcessInfo.processInfo.environment
        env["PATH"] = "/usr/bin:/bin:/usr/sbin:/sbin:" + (env["PATH"] ?? "")
        do {
            var args = [Paths.buildScript.path, "--gog", gog?.path ?? "", "--neoee", neoee?.path ?? "", "--lang", lang, "--game", game.path]
            if germanWanted, let g = german { args += ["--german-patch", g.path] }
            args.append(targetApp.path)
            try p.start("/bin/zsh", args: args, env: env)
        } catch {
            sawError = tr("Das Build-Skript konnte nicht gestartet werden (\(error.localizedDescription)).", "The build script could not be started (\(error.localizedDescription)).")
            finished(-1)
        }
    }

    private func writeLog(_ s: String) {
        logHandle?.write(Data((s + "\n").utf8))
    }

    private func handle(_ raw: String) {
        let line = raw.trimmingCharacters(in: CharacterSet(charactersIn: "\r"))
        writeLog(line)
        if !line.hasPrefix("@@PCT") { pendingLines.append(line) }
        if line.hasPrefix("@@STEP ") {
            let rest = line.dropFirst(7)
            let parts = rest.split(separator: " ", maxSplits: 1)
            if parts.count == 2 {
                let ij = parts[0].split(separator: "/")
                if ij.count == 2 { stepIndex = Int(ij[0]) ?? stepIndex; stepCount = Int(ij[1]) ?? stepCount }
                stepText = String(parts[1])
            }
        } else if line.hasPrefix("@@PCT ") {
            if let v = Double(line.dropFirst(6).trimmingCharacters(in: .whitespaces)) { percent = max(percent, min(100, v)) }
        } else if line.hasPrefix("@@ERROR") {
            sawError = String(line.dropFirst(7)).trimmingCharacters(in: .whitespaces)
        } else if line.hasPrefix("@@DONE") {
            sawDone = String(line.dropFirst(6)).trimmingCharacters(in: .whitespaces)
        }
    }

    private func flushLines() {
        guard !pendingLines.isEmpty else { return }
        logLines.append(contentsOf: pendingLines.map { $0.hasPrefix("@@") ? "▸ " + $0.dropFirst(2) : $0 })
        pendingLines.removeAll()
        if logLines.count > 500 { logLines.removeFirst(logLines.count - 500) }
    }

    private func finished(_ code: Int32) {
        flushLines()
        tick?.invalidate(); tick = nil; flushTimer?.invalidate(); flushTimer = nil
        if let a = activity { ProcessInfo.processInfo.endActivity(a); activity = nil }
        elapsed = Date().timeIntervalSince(startTime)
        writeLog("=== Ende, Exit-Code \(code), \(Sys.ago(elapsed))")
        try? logHandle?.close(); logHandle = nil
        proc = nil
        if cancelRequested { state = .cancelled }
        else if code == 0, let d = sawDone { percent = 100; state = .done(d); page = .done }
        else if let e = sawError { state = .failed(e) }
        else if code == 0 { state = .failed(tr("Das Bauen endete ohne Erfolgsmeldung.", "The build ended without a success message.")) }
        else { state = .failed(tr("Das Bauen wurde unerwartet beendet (Code \(code)).", "The build ended unexpectedly (code \(code)).")) }
    }

    /// Beim Beenden der App: Prozessgruppe sofort beenden
    func killNow() { if let g = proc?.pid, g > 0 { killpg(g, SIGKILL) } }

    func cancel() {
        cancelRequested = true
        stepText = tr("Wird abgebrochen …", "Cancelling …")
        proc?.terminateGroup()
    }

    var remaining: TimeInterval? {
        guard state == .running, percent >= 4, elapsed > 20 else { return nil }
        return elapsed / percent * (100 - percent)
    }

    func retry() { state = .idle; startBuild() }
    func showLogFile() {
        if FileManager.default.fileExists(atPath: Paths.logFile.path) {
            NSWorkspace.shared.activateFileViewerSelecting([Paths.logFile])
        } else {
            NSWorkspace.shared.open(Paths.logDir)
        }
    }
    func launchGame() {
        if case .done(let p) = state { NSWorkspace.shared.open(URL(fileURLWithPath: p.isEmpty ? targetApp.path : p)) }
    }
    func quit() { NSApp.terminate(nil) }

    var needsConfirmQuit: Bool { state == .running }
}
