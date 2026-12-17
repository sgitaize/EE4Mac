// Network.swift - eigene Adressen für die Multiplayer-Seite (Rechnername, LAN-IP, Tailscale-IP).
import Foundation
import Darwin

enum NetInfo {
    static let ports = "33334–33336"
    struct Addr { let iface: String; let ip: String; var tailscale: Bool { ip.hasPrefix("100.") && isCGNAT } 
        private var isCGNAT: Bool { let p = ip.split(separator: ".").compactMap { Int($0) }; return p.count == 4 && p[0] == 100 && (64...127).contains(p[1]) } }

    static var hostName: String { ProcessInfo.processInfo.hostName }
    static var localName: String { (Host.current().localizedName ?? hostName) }

    /// IPv4-Adressen aktiver Schnittstellen (ohne Loopback, ohne Link-Local)
    static func addresses() -> [Addr] {
        var out: [Addr] = []
        var ifap: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&ifap) == 0, let first = ifap else { return [] }
        defer { freeifaddrs(ifap) }
        var p: UnsafeMutablePointer<ifaddrs>? = first
        while let a = p?.pointee {
            defer { p = a.ifa_next }
            guard let sa = a.ifa_addr, sa.pointee.sa_family == UInt8(AF_INET), (a.ifa_flags & UInt32(IFF_UP)) != 0, (a.ifa_flags & UInt32(IFF_LOOPBACK)) == 0 else { continue }
            var buf = [CChar](repeating: 0, count: Int(NI_MAXHOST))
            if getnameinfo(sa, socklen_t(sa.pointee.sa_len), &buf, socklen_t(buf.count), nil, 0, NI_NUMERICHOST) == 0 {
                let ip = String(cString: buf)
                if !ip.hasPrefix("169.254.") { out.append(Addr(iface: String(cString: a.ifa_name), ip: ip)) }
            }
        }
        return out
    }
    static var lan: [Addr] { addresses().filter { !$0.tailscale } }
    /// EE_LAUNCHER_TS_IP (Test): "none" = keine Tailscale-Adresse, sonst diese Adresse
    static var tailscale: Addr? {
        if let t = ProcessInfo.processInfo.environment["EE_LAUNCHER_TS_IP"] { return t == "none" ? nil : Addr(iface: "utun", ip: t) }
        return addresses().first { $0.tailscale }
    }
    /// Nur dotted-quad IPv4 (a.b.c.d, je 0-255, ohne Leerraum/Ports/Namen)
    static func validIPv4(_ s: String) -> Bool {
        let p = s.split(separator: ".", omittingEmptySubsequences: false)
        return p.count == 4 && p.allSatisfy { !$0.isEmpty && $0.count <= 3 && $0.allSatisfy { "0123456789".contains($0) } && Int($0)! <= 255 }
    }
}
