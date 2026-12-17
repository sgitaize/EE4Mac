// App.swift - Einstieg. Testhilfen: EE_SETUP_KIT (Kit-Ordner), EE_SETUP_APPS (statt /Applications),
// EE_SETUP_SNAPSHOT=<png> (Fenster nach Verzögerung EE_SETUP_SNAP_DELAY s speichern), EE_SETUP_PAGE=<0..5>,
// EE_SETUP_AUTO=1 (Seiten automatisch weiterschalten bis zum Bau)
import SwiftUI
import AppKit

final class AppDelegate: NSObject, NSApplicationDelegate {
    var model: Model?
    func applicationDidFinishLaunching(_ n: Notification) {
        NSApp.setActivationPolicy(.regular)
        NSApp.activate(ignoringOtherApps: true)
        if let w = NSApp.windows.first { w.styleMask.remove(.resizable); w.center() }
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.4) { [weak self] in self?.testDriver() }
    }
    func applicationWillTerminate(_ n: Notification) { MainActor.assumeIsolated { model?.killNow() } }
    func applicationShouldTerminateAfterLastWindowClosed(_ app: NSApplication) -> Bool { true }

    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        guard let m = model, m.needsConfirmQuit else { return .terminateNow }
        let a = NSAlert()
        a.messageText = tr("Das Bauen läuft noch", "The build is still running")
        a.informativeText = tr("Wenn Sie das Setup jetzt beenden, wird das Bauen abgebrochen. Beim nächsten Mal beginnt es von vorn.", "If you quit now the build is cancelled and starts over next time.")
        a.addButton(withTitle: tr("Weiter bauen", "Keep building")); a.addButton(withTitle: tr("Abbrechen und beenden", "Cancel and quit"))
        if a.runModal() == .alertFirstButtonReturn { return .terminateCancel }
        m.cancel()
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.5) { NSApp.reply(toApplicationShouldTerminate: true) }
        return .terminateLater
    }

    @MainActor func testDriver() {
        guard let m = model else { return }
        let env = Paths.env
        if let pg = env["EE_SETUP_PAGE"], let i = Int(pg), let p = Page(rawValue: i) { m.goTo(p)
            if Paths.demo != nil && p == .done { m.elapsed = 1043; m.state = .done(m.targetApp.path) } }
        if env["EE_SETUP_AUTO"] == "1" {
            func step() {
                guard m.page.rawValue < Page.build.rawValue else { return }
                DispatchQueue.main.asyncAfter(deadline: .now() + 2.5) {
                    if m.canGoNext { m.next() }
                    step()
                }
            }
            step()
        }
        if env["EE_SETUP_LOG"] == "1" { m.showLog = true }
        if let c = env["EE_SETUP_CANCEL_AFTER"], let t = Double(c) {   // Testhilfe: Abbrechen per Zeitplan
            DispatchQueue.main.asyncAfter(deadline: .now() + t) { m.cancel() }
        }
        if let path = env["EE_SETUP_SNAPSHOT"] {
            let delay = Double(env["EE_SETUP_SNAP_DELAY"] ?? "3") ?? 3
            DispatchQueue.main.asyncAfter(deadline: .now() + delay) { Self.snapshot(path) }
        }
    }

    static func snapshot(_ path: String) {
        guard let v = NSApp.windows.first?.contentView,
              let rep = v.bitmapImageRepForCachingDisplay(in: v.bounds) else { exit(2) }
        v.cacheDisplay(in: v.bounds, to: rep)
        if let png = rep.representation(using: .png, properties: [:]) {
            try? png.write(to: URL(fileURLWithPath: path))
            FileHandle.standardError.write(Data("setup: Snapshot \(path)\n".utf8))
            if Paths.env["EE_SETUP_SNAP_EXIT"] != "0" { MainActor.assumeIsolated { (NSApp.delegate as? AppDelegate)?.model?.killNow() }; exit(0) }
        }
    }
}

@main
struct EESetupApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) var delegate
    @StateObject private var model = Model()
    var body: some Scene {
        WindowGroup("EE4Mac Setup") {
            ContentView(m: model)
                .onAppear { delegate.model = model }
        }
        .windowResizability(.contentSize)
        .commands { CommandGroup(replacing: .newItem) {} }
    }
}
