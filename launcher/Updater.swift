// Updater.swift - Releases von sgitaize/EE4Mac prüfen und das Paket (EE4Mac-Installer.pkg bzw. EE4Mac-Kit-*.zip) laden.
// Das Einspielen macht das Paket selbst (Doppelklick); Spielstände und Einstellungen liegen außerhalb der App und bleiben.
import SwiftUI
import AppKit
import CryptoKit

struct ReleaseInfo {
    var tag: String, name: String, notes: String, page: String
    var assetName: String?, assetURL: URL?, assetSize: Int = 0, sha256: String?
    var prerelease = false          // GitHub-Flag prerelease oder Vorabkennung im Tag (1.1.0-beta.2)
}

/// Update-Kanal: stabil (nur Releases ohne Vorabkennung) oder Beta (auch Vorabversionen, z. B. 1.1.0-beta.2)
enum UpdateChannel: String { case stable, beta }

enum UpdateCheck {
    enum Failure: Error, Equatable { case notFound, rateLimit, http(Int), network(String), format }
    enum Verdict: Equatable { case newer, same, ahead, unknown }

    static func strip(_ s: String) -> String { s.hasPrefix("v") || s.hasPrefix("V") ? String(s.dropFirst()) : s }

    /// X.Y.Z[-Vorabversion]: Zahlen + Vorabkennung (nil = keine). Alles andere (z. B. "dev") ist nicht vergleichbar.
    static func parse(_ s: String) -> (nums: [Int], pre: String?)? {
        let t = strip(s.trimmingCharacters(in: .whitespacesAndNewlines))
        let halves = t.split(separator: "-", maxSplits: 1, omittingEmptySubsequences: false)
        guard let head = halves.first else { return nil }
        let p = head.split(separator: ".", omittingEmptySubsequences: false).map { Int($0) }
        guard !p.isEmpty, !p.contains(where: { $0 == nil }) else { return nil }
        return (p.map { $0! }, halves.count > 1 ? String(halves[1]) : nil)
    }
    /// -1: installiert ist älter, 0 gleich, 1 neuer, nil: nicht vergleichbar (Entwicklerstand).
    /// Vorabversionen sind älter als ihre Hauptversion (1.0.0-rc1 < 1.0.0).
    static func compare(installed: String, release: String) -> Int? {
        guard var (a, pa) = parse(installed), var (b, pb) = parse(release) else { return nil }
        while a.count < b.count { a.append(0) }; while b.count < a.count { b.append(0) }
        for (x, y) in zip(a, b) where x != y { return x < y ? -1 : 1 }
        switch (pa, pb) {
        case (nil, nil): return 0
        case (nil, _): return 1
        case (_, nil): return -1
        case (let x?, let y?): return x == y ? 0 : (x.compare(y, options: .numeric) == .orderedAscending ? -1 : 1)
        }
    }
    static func verdict(installed: String, release: String) -> Verdict {
        switch compare(installed: installed, release: release) {
        case .some(-1): return .newer
        case .some(1): return .ahead
        case .some: return .same
        case .none: return .unknown      // Entwicklerstand: Release anbieten
        }
    }

    static func parseRelease(_ d: Data) -> ReleaseInfo? {
        guard let o = try? JSONSerialization.jsonObject(with: d) as? [String: Any], let tag = o["tag_name"] as? String else { return nil }
        var r = ReleaseInfo(tag: tag, name: o["name"] as? String ?? tag, notes: o["body"] as? String ?? "", page: o["html_url"] as? String ?? Paths.projectURL + "/releases")
        let assets = o["assets"] as? [[String: Any]] ?? []
        func named(_ prefix: String, _ ext: String) -> [String: Any]? {
            assets.first { ($0["name"] as? String).map { $0.hasPrefix(prefix) && $0.hasSuffix(ext) } ?? false }
        }
        if let a = named("EE4Mac-Installer", ".pkg") ?? named("EE4Mac-Kit-", ".zip") {
            r.assetName = (a["name"] as? String).map { ($0 as NSString).lastPathComponent }     // nie ein Pfad aus dem Netz
            r.assetURL = (a["browser_download_url"] as? String).flatMap(URL.init(string:))
            r.assetSize = a["size"] as? Int ?? 0
            if let d = a["digest"] as? String, d.hasPrefix("sha256:") { r.sha256 = String(d.dropFirst(7)).lowercased() }
        }
        r.prerelease = (o["prerelease"] as? Bool) == true || UpdateCheck.parse(tag)?.pre != nil
        // Entwürfe sind für Nutzer kein Update
        if (o["draft"] as? Bool) == true { return nil }
        return r
    }

    /// Antwort der GitHub-API: ein einzelnes Release (/releases/latest) oder eine Liste (/releases?per_page=20).
    /// Entwürfe fallen immer weg; im Kanal stabil auch Vorabversionen; übrig bleibt das höchste Semver (Tags ohne Semver werden übersprungen).
    /// nil = Antwort nicht lesbar; .some(nil) = nichts passend (Liste leer, nur Entwürfe/Vorabversionen).
    static func pick(_ d: Data, channel: UpdateChannel) -> ReleaseInfo?? {
        guard let j = try? JSONSerialization.jsonObject(with: d) else { return nil }
        if j is [String: Any] {
            guard let r = parseRelease(d) else { return nil }
            return .some(channel == .stable && r.prerelease ? nil : r)
        }
        guard let arr = j as? [Any] else { return nil }
        var best: ReleaseInfo?
        for e in arr {
            guard JSONSerialization.isValidJSONObject(e), let ed = try? JSONSerialization.data(withJSONObject: e),
                  let r = parseRelease(ed), parse(r.tag) != nil else { continue }
            if channel == .stable && r.prerelease { continue }
            if let b = best, compare(installed: b.tag, release: r.tag) != -1 { continue }
            best = r
        }
        return .some(best)
    }

    /// Release-Quelle: EE4MAC_UPDATE_API = URL (http/https/file) oder Dateipfad mit Release-JSON (Tests), sonst GitHub.
    static func source(_ channel: UpdateChannel) -> URL {
        if let e = Paths.env["EE4MAC_UPDATE_API"], !e.isEmpty {
            if let u = URL(string: e), u.scheme != nil { return u }
            return URL(fileURLWithPath: e)
        }
        return URL(string: "https://api.github.com/repos/\(Paths.env["EE4MAC_UPDATE_REPO"] ?? Paths.repo)/releases" + (channel == .beta ? "?per_page=20" : "/latest"))!
    }

    static func fetch(_ channel: UpdateChannel = .stable) async -> Result<ReleaseInfo, Failure> {
        let url = source(channel)
        do {
            if url.isFileURL {
                guard let d = try? Data(contentsOf: url) else { return .failure(.notFound) }
                guard let p = pick(d, channel: channel) else { return .failure(.format) }
                guard let r = p else { return .failure(.notFound) }
                return .success(r)
            }
            var req = URLRequest(url: url)
            req.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept")
            req.setValue("EE4Mac-Launcher/\(Paths.appVersion)", forHTTPHeaderField: "User-Agent")
            req.timeoutInterval = 15
            let (d, resp) = try await URLSession.shared.data(for: req)
            let code = (resp as? HTTPURLResponse)?.statusCode ?? 0
            if code == 404 { return .failure(.notFound) }
            if code == 403 || code == 429 { return .failure(.rateLimit) }
            guard code == 200 else { return .failure(.http(code)) }
            guard let p = pick(d, channel: channel) else { return .failure(.format) }
            guard let r = p else { return .failure(.notFound) }
            return .success(r)
        } catch { return .failure(.network((error as NSError).localizedDescription)) }
    }

    static func sha256(ofFile path: String) -> String? {
        guard let h = FileHandle(forReadingAtPath: path) else { return nil }
        defer { try? h.close() }
        var sha = SHA256()
        while let c = try? h.read(upToCount: 1 << 20), !c.isEmpty { sha.update(data: c) }
        return sha.finalize().map { String(format: "%02x", $0) }.joined()
    }
    /// Zielordner des Pakets (Standard ~/Downloads; EE4MAC_DOWNLOAD_DIR für Tests)
    static var downloadDir: String { Paths.env["EE4MAC_DOWNLOAD_DIR"].flatMap { $0.isEmpty ? nil : $0 } ?? NSHomeDirectory() + "/Downloads" }

    enum DownloadError: Error { case failed(String), digest }
    /// Paket laden und, wenn das Release eine Prüfsumme nennt, dagegen prüfen. Bei Abweichung wird die Datei gelöscht.
    static func download(_ r: ReleaseInfo, progress: ((Double) -> Void)? = nil) async -> Result<String, DownloadError> {
        guard let u = r.assetURL, let n = r.assetName else { return .failure(.failed("no asset")) }
        let dest = downloadDir + "/" + n
        return await withCheckedContinuation { cont in
            let task = URLSession.shared.downloadTask(with: u) { tmp, resp, err in
                if let h = resp as? HTTPURLResponse, h.statusCode != 200 { cont.resume(returning: .failure(.failed("HTTP \(h.statusCode)"))); return }
                guard let tmp = tmp, err == nil else { cont.resume(returning: .failure(.failed(err?.localizedDescription ?? "?"))); return }
                let fm = FileManager.default
                try? fm.createDirectory(atPath: downloadDir, withIntermediateDirectories: true)
                try? fm.removeItem(atPath: dest)
                guard (try? fm.moveItem(at: tmp, to: URL(fileURLWithPath: dest))) != nil else { cont.resume(returning: .failure(.failed("move"))); return }
                if let want = r.sha256, sha256(ofFile: dest) != want { try? fm.removeItem(atPath: dest); cont.resume(returning: .failure(.digest)); return }
                cont.resume(returning: .success(dest))
            }
            if let progress = progress {
                let o = task.progress.observe(\.fractionCompleted) { p, _ in progress(p.fractionCompleted) }
                observers.append(o)
            }
            task.resume()
        }
    }
    nonisolated(unsafe) private static var observers: [NSKeyValueObservation] = []

    /// Versteckter CLI-Schalter (Tests, ohne Fenster):
    ///   launcher --check-update [--installed X.Y.Z] [--channel stable|beta] [--download]
    /// Quelle per EE4MAC_UPDATE_API (Datei/URL), Zielordner per EE4MAC_DOWNLOAD_DIR.
    /// Ausgabe: eine Zeile "result: newer|same|ahead|unknown latest=… installed=… asset=…" oder "failure: …".
    /// Exit 0 bei Ergebnis, 1 bei Fehler, 2 bei misslungenem Download/Prüfsumme.
    static func cli(_ args: [String]) -> Never {
        let inst = args.firstIndex(of: "--installed").flatMap { $0 + 1 < args.count ? args[$0 + 1] : nil } ?? Paths.appVersion
        let sem = DispatchSemaphore(value: 0)
        var code: Int32 = 0
        let ch = args.firstIndex(of: "--channel").flatMap { $0 + 1 < args.count ? UpdateChannel(rawValue: args[$0 + 1]) : nil } ?? UpdateChannel(rawValue: Settings.load().updateChannel) ?? .stable
        Task.detached {
            switch await fetch(ch) {
            case .success(let r):
                let v = verdict(installed: inst, release: r.tag)
                print("result: \(v) latest=\(strip(r.tag)) installed=\(inst) asset=\(r.assetName ?? "-") sha256=\(r.sha256 ?? "-") pre=\(r.prerelease) channel=\(ch.rawValue)")
                if args.contains("--download"), v == .newer || v == .unknown {
                    switch await download(r) {
                    case .success(let p): print("downloaded: \(p)")
                    case .failure(.digest): print("failure: digest"); code = 2
                    case .failure(.failed(let m)): print("failure: download \(m)"); code = 2
                    }
                }
            case .failure(let f): print("failure: \(f)"); code = 1
            }
            sem.signal()
        }
        sem.wait(); exit(code)
    }
}

@MainActor
final class UpdateModel: ObservableObject {
    @Published var message = ""
    @Published var info: ReleaseInfo?
    @Published var newer = false
    @Published var busy = false
    @Published var progress = -1.0
    @Published var downloaded: String?
    /// Version eines still gefundenen Updates (Hinweisleiste); nil = nichts bekannt
    @Published var available: String?
    @Published var availableBeta = false

    /// Start-Prüfung: still, höchstens 1x pro 24 h, nur wenn eingeschaltet und kein Entwicklerstand. Fehler werden ignoriert.
    /// EE_LAUNCHER_FORCE_CHECK=1 (Test) überspringt Entwicklerstand und Zeitgrenze und merkt sich nichts.
    func silentCheck(_ m: Model) async {
        let force = Paths.env["EE_LAUNCHER_FORCE_CHECK"] == "1"
        guard m.cfg.autoUpdateCheck, !busy else { return }
        if !force {
            guard UpdateCheck.parse(Paths.appVersion) != nil else { return }
            guard Date().timeIntervalSince1970 - m.cfg.lastUpdateCheck >= 24 * 3600 else { return }
        }
        guard case .success(let rel) = await UpdateCheck.fetch(m.channel) else { return }
        if !force { m.cfg.lastUpdateCheck = Date().timeIntervalSince1970 }
        guard UpdateCheck.verdict(installed: Paths.appVersion, release: rel.tag) == .newer, info == nil else { return }
        info = rel; newer = true; available = UpdateCheck.strip(rel.tag); availableBeta = rel.prerelease
        message = L(rel.prerelease ? "about.newerBeta" : "about.newer", UpdateCheck.strip(rel.tag), Paths.appVersion)
    }

    func check(_ channel: UpdateChannel = .stable) {
        busy = true; message = L("about.checking"); info = nil; available = nil; availableBeta = false; newer = false; downloaded = nil
        Task {
            let r = await UpdateCheck.fetch(channel)
            busy = false
            switch r {
            case .failure(.notFound): message = L("about.noRelease")
            case .failure(.rateLimit): message = L("about.rateLimit")
            case .failure(.http(let c)): message = L("about.httpFail", c)
            case .failure(.network(let m)): message = L("about.netFail", m)
            case .failure(.format): message = L("about.netFail", "format")
            case .success(let rel):
                info = rel
                let v = Paths.appVersion
                switch UpdateCheck.verdict(installed: v, release: rel.tag) {
                case .newer, .unknown: newer = true; message = L(rel.prerelease ? "about.newerBeta" : "about.newer", UpdateCheck.strip(rel.tag), v)   // Entwicklerstand: Release anbieten
                case .ahead: message = L("about.ahead", v, UpdateCheck.strip(rel.tag))
                case .same: message = L("about.upToDate", v)
                }
            }
        }
    }

    func download() {
        guard let rel = info, rel.assetURL != nil else { if let p = info?.page, let u = URL(string: p) { NSWorkspace.shared.open(u) }; return }
        busy = true; progress = 0
        Task {
            let r = await UpdateCheck.download(rel) { p in DispatchQueue.main.async { self.progress = p } }
            busy = false; progress = -1
            switch r {
            case .success(let dest):
                downloaded = dest; message = L("about.downloadedRebuild", dest)
                NSWorkspace.shared.activateFileViewerSelecting([URL(fileURLWithPath: dest)])
            case .failure(.digest): message = L("about.digestFail")
            case .failure(.failed(let m)): message = L("about.netFail", m)
            }
        }
    }
}
