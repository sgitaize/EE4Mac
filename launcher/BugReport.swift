// BugReport.swift - Diagnose-Paket: Logs (~/Library/Logs/EE4Mac/*.log, alte ee-recomp*.log), Setup-Log, Version, macOS, Mac-Modell.
// Zip auf dem Schreibtisch, im Finder gezeigt. Nichts wird gesendet; Benutzername in Pfaden -> „~“. Keine Spieldateien.
import Foundation
import AppKit

enum BugReport {
    static var macModel: String {
        var n = 0; sysctlbyname("hw.model", nil, &n, nil, 0)
        var b = [CChar](repeating: 0, count: max(n, 1)); sysctlbyname("hw.model", &b, &n, nil, 0)
        return String(cString: b)
    }
    static func anonymize(_ s: String) -> String {
        s.replacingOccurrences(of: Paths.home, with: "~").replacingOccurrences(of: NSUserName(), with: "<user>")
    }

    static func summary(settings: Settings, screen: ScreenSpec) -> String {
        var t = "EE4Mac bug report \(ISO8601DateFormatter().string(from: Date()))\n\n"
        t += "Version: \(Paths.versionText)\nmacOS: \(ProcessInfo.processInfo.operatingSystemVersionString)\nMac: \(macModel), \(ProcessInfo.processInfo.physicalMemory >> 30) GB RAM\n"
        t += "Display: \(screen.summary)\nGame folder: \(Paths.gameBase)\n"
        for k in GameKind.allCases {
            let g = Paths.gameBase + "/" + k.gameDir
            t += "\(k.rawValue): \(FileManager.default.fileExists(atPath: g) ? "present" : "MISSING") (\(g))\n"
        }
        if let d = try? JSONEncoder().encode(settings), let j = String(data: d, encoding: .utf8) { t += "Settings: \(j)\n" }
        return anonymize(t)
    }

    /// Paket bauen; gibt den Zip-Pfad zurück
    static func make(settings: Settings, screen: ScreenSpec, desktop: String = NSHomeDirectory() + "/Desktop") throws -> String {
        let fm = FileManager.default
        let f = DateFormatter(); f.dateFormat = "yyyy-MM-dd_HHmm"
        let name = "EE4Mac-Report-" + f.string(from: Date())
        let work = NSTemporaryDirectory() + "ee4mac-report-" + UUID().uuidString, dir = work + "/" + name
        try fm.createDirectory(atPath: dir, withIntermediateDirectories: true)
        defer { try? fm.removeItem(atPath: work) }
        try summary(settings: settings, screen: screen).write(toFile: dir + "/report.txt", atomically: true, encoding: .utf8)
        func add(_ src: String, _ dst: String) {
            guard let fh = FileHandle(forReadingAtPath: src) else { return }
            defer { try? fh.close() }
            let len = (try? fh.seekToEnd()) ?? 0, cap: UInt64 = 4 << 20
            try? fh.seek(toOffset: len > cap ? len - cap : 0)
            guard let d = try? fh.readToEnd() else { return }
            let s = String(data: d, encoding: .utf8) ?? String(data: d, encoding: .isoLatin1) ?? ""
            try? anonymize(s).write(toFile: dir + "/" + dst, atomically: true, encoding: .utf8)
        }
        let logs = Paths.logs
        for n in (try? fm.contentsOfDirectory(atPath: logs)) ?? [] where n.hasSuffix(".log") { add(logs + "/" + n, n) }
        let old = NSHomeDirectory() + "/Library/Logs"
        for n in (try? fm.contentsOfDirectory(atPath: old)) ?? [] where n.hasPrefix("ee-recomp") && n.hasSuffix(".log") { add(old + "/" + n, "alt-" + n) }
        for k in GameKind.allCases { add(Paths.userDir(k) + "/logfile.txt", "logfile-\(k.rawValue).txt") }
        try? fm.createDirectory(atPath: desktop, withIntermediateDirectories: true)
        let zip = desktop + "/" + name + ".zip"
        let p = Process()
        p.executableURL = URL(fileURLWithPath: "/usr/bin/ditto")
        p.arguments = ["-c", "-k", "--keepParent", dir, zip]
        try p.run(); p.waitUntilExit()
        guard p.terminationStatus == 0 else { throw NSError(domain: "EE4Mac", code: Int(p.terminationStatus), userInfo: [NSLocalizedDescriptionKey: "ditto \(p.terminationStatus)"]) }
        return zip
    }

    static func cli() -> Never {
        let out = NSTemporaryDirectory() + "ee4mac-report-test"
        do { let z = try make(settings: Settings(), screen: ScreenSpec(), desktop: out); print(z); exit(0) }
        catch { print("fail: \(error.localizedDescription)"); exit(1) }
    }
}
