// HungGame.swift - laufende und hängende Spielprozesse (ee, eeaoc) erkennen.
import Foundation
import Darwin

enum HungGame {
    struct Proc { let pid: Int32; let name: String; let started: Date; let zombie: Bool; let exiting: Bool }
    static let names: Set<String> = ["ee", "eeaoc"]

    /// Alle ee/eeaoc-Prozesse (alle Benutzer) mit Zustand
    static func processes() -> [Proc] {
        var mib: [Int32] = [CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0]
        var size = 0
        guard sysctl(&mib, 4, nil, &size, nil, 0) == 0, size > 0 else { return [] }
        let stride = MemoryLayout<kinfo_proc>.stride
        var procs = [kinfo_proc](repeating: kinfo_proc(), count: size / stride + 32)
        size = procs.count * stride
        guard sysctl(&mib, 4, &procs, &size, nil, 0) == 0 else { return [] }
        var out: [Proc] = []
        for var p in procs.prefix(size / stride) {
            let name = withUnsafeBytes(of: &p.kp_proc.p_comm) { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) }
            guard names.contains(name) else { continue }
            let tv = p.kp_proc.p_starttime
            out.append(Proc(pid: p.kp_proc.p_pid, name: name, started: Date(timeIntervalSince1970: Double(tv.tv_sec) + Double(tv.tv_usec) / 1e6),
                            zombie: Int32(p.kp_proc.p_stat) == SZOMB, exiting: (p.kp_proc.p_flag & P_WEXIT) != 0))
        }
        return out
    }
    static func find() -> [Proc] { processes().filter { $0.zombie || $0.exiting } }

    /// Zweimal im Abstand von `recheck` Sekunden: ein gerade endendes Spiel ist kurz Zombie, bis es abgeholt wird
    static func findStuck(recheck: Double = 5) async -> [Proc] {
        let first = find()
        guard !first.isEmpty else { return [] }
        try? await Task.sleep(nanoseconds: UInt64(recheck * 1e9))
        let again = Set(find().map(\.pid))
        return first.filter { again.contains($0.pid) }
    }

    /// Testhilfe: launcher --hung-test [recheck_s]
    static func cli(_ args: [String]) -> Never {
        var recheck = 0.0
        if let i = args.firstIndex(of: "--hung-test"), i + 1 < args.count, let r = Double(args[i + 1]) { recheck = r }
        let sem = DispatchSemaphore(value: 0)
        var list: [Proc] = []
        Task.detached { list = recheck > 0 ? await findStuck(recheck: recheck) : find(); sem.signal() }
        sem.wait()
        for p in list { print("hung \(p.pid) \(p.name) \(p.zombie ? "Z" : "E")") }
        print(list.isEmpty ? "none" : "stuck")
        exit(list.isEmpty ? 0 : 1)
    }
}
