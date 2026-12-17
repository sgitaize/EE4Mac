// Strings.swift - alle Texte der Oberfläche an einer Stelle: Schlüssel -> [Deutsch, Englisch].
// Weitere Sprachen (alles, was NeoEE kann): Spalte anhängen und Lang.all/Lang.index erweitern.
import Foundation

enum Lang: String, CaseIterable {
    case auto, de, en
    static var current: Lang {
        let s = UserDefaults.standard.string(forKey: "ee4mac.lang") ?? "auto"
        return Lang(rawValue: s) ?? .auto
    }
    /// Spaltenindex in der Tabelle (0 = Deutsch, 1 = Englisch)
    static var index: Int {
        switch current {
        case .de: return 0
        case .en: return 1
        case .auto: return (Locale.preferredLanguages.first ?? "en").hasPrefix("de") ? 0 : 1
        }
    }
}

/// L("key") liefert den Text in der gewählten Sprache; fehlt der Schlüssel, erscheint er selbst (fällt im Test auf).
func L(_ key: String, _ args: CVarArg...) -> String {
    guard let row = Strings.table[key] else { return key }
    let t = row[min(Lang.index, row.count - 1)]
    return args.isEmpty ? t : String(format: t, arguments: args)
}

enum Strings {
    static let table: [String: [String]] = [
        // Seitenleiste
        "nav.play": ["Spielen", "Play"],
        "nav.settings": ["Einstellungen", "Settings"],
        "nav.mp": ["Multiplayer", "Multiplayer"],
        "nav.about": ["Info & Updates", "About & Updates"],
        // Spielen
        "play.title": ["Spielen", "Play"],
        "play.sub": ["Wähle das Spiel. Bildschirm und Auflösung stellt der Launcher automatisch ein.", "Pick a game. The launcher sets screen and resolution automatically."],
        "game.ee": ["Empire Earth", "Empire Earth"],
        "game.aoc": ["Zeitalter der Eroberungen", "The Art of Conquest"],
        "game.ee.sub": ["Grundspiel", "Base game"],
        "game.aoc.sub": ["Erweiterung", "Expansion"],
        "play.start": ["Starten", "Start"],
        "play.running": ["Läuft", "Running"],
        "play.stop": ["Spiel beenden", "Quit game"],
        "play.kill": ["Erzwingen", "Force quit"],
        "play.stopping": ["Beende …", "Quitting …"],
        "play.missing": ["Spiel-Programm nicht gefunden: %@", "Game program not found: %@"],
        "play.missingGame": ["Spielordner nicht gefunden: %@. Wurde er verschoben? Setup noch einmal ausführen.", "Game folder not found: %@. Was it moved? Run the setup again."],
        "play.ended": ["Spiel beendet.", "Game ended."],
        "play.endedCode": ["Spiel beendet (Code %d). Log: %@", "Game ended (code %d). Log: %@"],
        "play.started": ["%@ läuft.", "%@ is running."],
        "play.startFail": ["Start fehlgeschlagen: %@", "Start failed: %@"],
        "play.screenNow": ["Das Spiel startet auf: %@", "The game starts on: %@"],
        "play.screenHint": ["Verschiebe dieses Fenster auf einen anderen Bildschirm, um das Spiel dort zu starten.", "Move this window to another display to start the game there."],
        "play.hung": ["Ein früheres Spiel hängt beim Beenden fest (PID %@). Es kann den Mac wach halten; „Erzwingen“ oder ein Neustart hilft.", "A previous game is stuck while quitting (PID %@). It can keep the Mac awake; “Force quit” or a restart helps."],
        "play.log": ["Log zeigen", "Show log"],
        "play.otherRunning": ["Ein Spiel läuft bereits (außerhalb des Launchers).", "A game is already running (outside the launcher)."],
        // Bildschirm
        "scr.title": ["Bildschirm", "Display"],
        "scr.auto": ["Automatisch", "Automatic"],
        "scr.manual": ["Manuell", "Manual"],
        "scr.autoHint": ["Vollbild auf dem Bildschirm dieses Fensters, in seiner nativen Auflösung (Retina: volle Pixel) und mit der Bildrate des Bildschirms.", "Full screen on the display of this window, at its native resolution (Retina: full pixels) and at the display's refresh rate."],
        "scr.mode": ["Darstellung", "Mode"],
        "scr.full": ["Vollbild", "Full screen"],
        "scr.window": ["Fenster", "Window"],
        "scr.res": ["Auflösung", "Resolution"],
        "scr.resCustom": ["Eigene …", "Custom …"],
        "scr.fps": ["Bildrate", "Frame rate"],
        "scr.fpsAuto": ["Wie Bildschirm (%d Hz)", "Match display (%d Hz)"],
        "scr.fpsFixed": ["Feste Obergrenze", "Fixed cap"],
        "scr.fpsOff": ["Unbegrenzt", "Unlimited"],
        "scr.fpsCap": ["Bilder pro Sekunde", "Frames per second"],
        "scr.info": ["Bildschirm %d von %d: %d×%d Punkte, %d×%d Pixel (×%d), %d Hz", "Display %d of %d: %d×%d points, %d×%d pixels (×%d), %d Hz"],
        "scr.windowHint": ["Im Fenster wählst du die Größe; F11 im Spiel schaltet zwischen Fenster und Vollbild.", "In a window you choose the size; F11 in the game toggles window and full screen."],
        // Einstellungen
        "set.title": ["Einstellungen", "Settings"],
        "set.sub": ["Die Schalter gelten für den nächsten Spielstart.", "These apply to the next game start."],
        "set.lang": ["Sprache des Launchers", "Launcher language"],
        "set.langAuto": ["Wie das System", "Like the system"],
        "set.game": ["Spiel", "Game"],
        "set.camera": ["Erweiterte Kamera (dreXmod)", "Extended camera (dreXmod)"],
        "set.cameraHint": ["Weiter herauszoomen, größere Sichtweite. Nur Empire Earth; „Zeitalter der Eroberungen“ hat eigene Kamera-Regeln.", "Zoom out further, longer view distance. Empire Earth only; The Art of Conquest has its own camera rules."],
        "set.mouse": ["Maus und Scrollen", "Mouse and scrolling"],
        "set.mouseRel": ["Relative Mausbewegung (alter Modus)", "Relative mouse motion (old mode)"],
        "set.mouseHint": ["Standard: der Spielzeiger folgt dem Mac-Zeiger. Der alte Modus hilft nur bei Zeigerproblemen. Die Scrollgeschwindigkeit stellst du im Spiel unter Optionen ein.", "Default: the game cursor follows the Mac pointer. The old mode only helps with pointer problems. Set the scroll speed in the game under Options."],
        "set.retina": ["Retina-Schärfe", "Retina sharpness"],
        "set.retinaHint": ["Zeichnet in vollen Bildschirmpixeln. Ausschalten spart Leistung auf schwächeren Macs.", "Draws at full display pixels. Turn off to save performance on slower Macs."],
        "set.music": ["Musik", "Music"],
        "set.musicOn": ["Musik an", "Music on"],
        "set.musicGain": ["Musik-Lautstärke", "Music volume"],
        "set.instr": ["Instrumente", "Instruments"],
        "set.instrStd": ["Standard (macOS-GS-Instrumente)", "Standard (macOS GS instruments)"],
        "set.instrCustom": ["Eigene gm.dls", "Custom gm.dls"],
        "set.instrPick": ["gm.dls wählen …", "Choose gm.dls …"],
        "set.instrHint": ["Optional: die General-MIDI-Sammlung von Windows (gm.dls), falls du sie besitzt. Einzelne Instrumente einiger Stücke klingen damit wie im Original.", "Optional: Windows' General MIDI collection (gm.dls) if you own it. Some instruments of some pieces then sound like the original."],
        "set.reset": ["Standard", "Reset to defaults"],
        "set.resetDone": ["Alle Einstellungen zurückgesetzt.", "All settings reset."],
        // Multiplayer
        "mp.title": ["Multiplayer", "Multiplayer"],
        "mp.sub": ["Spielen im LAN oder über ein privates Netz (Tailscale).", "Play on a LAN or over a private network (Tailscale)."],
        "mp.you": ["Dein Mac", "Your Mac"],
        "mp.host": ["Rechnername", "Computer name"],
        "mp.ip": ["IP-Adresse", "IP address"],
        "mp.noIp": ["keine Netzwerkverbindung", "no network connection"],
        "mp.tailscale": ["Tailscale-Adresse", "Tailscale address"],
        "mp.copy": ["Kopieren", "Copy"],
        "mp.refresh": ["Neu lesen", "Refresh"],
        "mp.lan": ["Lokales Netzwerk erlauben", "Allow local network access"],
        "mp.lanHint": ["Beim ersten Mehrspieler-Start fragt macOS, ob das Spiel Geräte im lokalen Netzwerk finden darf. Erlaube es; sonst sieht dich niemand. Nachträglich: Systemeinstellungen, Datenschutz & Sicherheit, Lokales Netzwerk.", "On the first multiplayer start macOS asks whether the game may find devices on the local network. Allow it, otherwise nobody sees you. Later: System Settings, Privacy & Security, Local Network."],
        "mp.openPrivacy": ["Systemeinstellungen öffnen", "Open System Settings"],
        "mp.ports": ["Ports", "Ports"],
        "mp.portsHint": ["Das Spiel nutzt TCP/UDP 33334 bis 33336. In der Firewall (Router, Mac) freigeben, wenn Mitspieler nicht zu dir finden.", "The game uses TCP/UDP 33334 to 33336. Allow them in your firewall (router, Mac) if players cannot reach you."],
        "mp.tsHint": ["Mit Freunden außerhalb deines Netzes: Tailscale auf beiden Macs installieren, im selben Netz anmelden und oben „Über Tailscale/VPN spielen“ einschalten (Spielleiter: eröffnen, Mitspieler: beitreten mit der Adresse des Spielleiters).", "With friends outside your network: install Tailscale on both Macs, join the same network and turn on “Play over Tailscale/VPN” above (host: open a game, others: join with the host's address)."],
        "mp.vpn": ["Über Tailscale/VPN spielen", "Play over Tailscale/VPN"],
        "mp.vpnOn": ["Tailscale-Modus verwenden", "Use Tailscale mode"],
        "mp.vpnHost": ["Spiel eröffnen", "Host a game"],
        "mp.vpnJoin": ["Spiel beitreten", "Join a game"],
        "mp.vpnMine": ["Deine Tailscale-Adresse (an Mitspieler weitergeben)", "Your Tailscale address (give it to the others)"],
        "mp.vpnHostAddr": ["Adresse des Spielleiters", "Host's address"],
        "mp.vpnHostHint": ["Die Tailscale-Adresse (100.x.y.z), die dir der Spielleiter nennt. Nur IPv4.", "The Tailscale address (100.x.y.z) the host gives you. IPv4 only."],
        "mp.vpnBadHost": ["Multiplayer über Tailscale: Adresse des Spielleiters fehlt oder ist ungültig (erwartet a.b.c.d).", "Multiplayer over Tailscale: the host's address is missing or invalid (expected a.b.c.d)."],
        "mp.vpnInvalid": ["Ungültige IPv4-Adresse", "Invalid IPv4 address"],
        "mp.vpnNone": ["Keine Tailscale-Adresse gefunden. Tailscale installieren und anmelden, dann „Neu lesen“. Bis dahin gilt das normale LAN-Verhalten.", "No Tailscale address found. Install Tailscale and sign in, then press Refresh. Until then the normal LAN behavior applies."],
        "mp.vpnHostNote": ["Du eröffnest das Spiel im Spiel wie gewohnt (LAN-Spiel); es wird über deine Tailscale-Adresse angeboten.", "Create the game in the game as usual (LAN game); it is offered on your Tailscale address."],
        "mp.vpnJoinNote": ["Im Spiel „LAN-Spiel beitreten“ wählen: das Spiel des Spielleiters erscheint in der Liste.", "In the game choose “Join LAN game”: the host's game appears in the list."],
        "mp.same": ["Alle Mitspieler brauchen dieselbe Spielversion (mit NeoEE) und dieselbe Sprachversion.", "All players need the same game version (with NeoEE) and the same language version."],
        "mp.neoee": ["Die NeoEE-Internet-Lobby ist in dieser Version noch nicht nutzbar.", "The NeoEE internet lobby is not usable in this version yet."],
        // Info
        "about.title": ["Info & Updates", "About & Updates"],
        "about.version": ["Version", "Version"],
        "about.project": ["Projektseite", "Project page"],
        "about.check": ["Nach Updates suchen", "Check for updates"],
        "about.checking": ["Suche …", "Checking …"],
        "about.upToDate": ["Du hast die neueste Version (%@).", "You have the latest version (%@)."],
        "about.newer": ["Neue Version %@ verfügbar (installiert: %@).", "New version %@ available (installed: %@)."],
        "about.ahead": ["Diese Version (%@) ist neuer als das letzte Release (%@).", "This version (%@) is newer than the latest release (%@)."],
        "about.download": ["Paket laden", "Download package"],
        "about.releasePage": ["Release-Seite öffnen", "Open release page"],
        "about.downloading": ["Lade %d %% …", "Downloading %d %% …"],
        "about.downloaded": ["Geladen: %@. Zum Aktualisieren das Paket öffnen; Spielstände und Einstellungen bleiben.", "Downloaded: %@. Open the package to update; saves and settings are kept."],
        "about.rateLimit": ["Update-Abfrage vorübergehend gesperrt (GitHub-Limit). Später erneut versuchen oder die Release-Seite öffnen.", "Update check temporarily blocked (GitHub rate limit). Try again later or open the release page."],
        "about.digestFail": ["Die Prüfsumme des geladenen Pakets stimmt nicht. Die Datei wurde gelöscht; bitte erneut laden oder von der Release-Seite holen.", "The downloaded package does not match its checksum. The file was deleted; download again or get it from the release page."],
        "about.downloadedRebuild": ["Geladen: %@. Paket öffnen: es installiert EE4Mac Setup, das die App aus deinem Spiel neu baut (wie bei der Erstinstallation, ca. 15 Minuten). Spielstände und Einstellungen bleiben.", "Downloaded: %@. Open the package: it installs EE4Mac Setup, which rebuilds the app from your game (like the first install, about 15 minutes). Saves and settings are kept."],
        "about.noRelease": ["Noch kein Release veröffentlicht.", "No release published yet."],
        "about.netFail": ["Update-Server nicht erreichbar (%@).", "Update server not reachable (%@)."],
        "about.httpFail": ["Update-Server antwortet mit Fehler %d.", "Update server answered with error %d."],
        "about.saves": ["Spielstände zeigen", "Show saved games"],
        "about.savesOf": ["Spielstände: %@", "Saved games: %@"],
        "about.report": ["Fehlerbericht erstellen", "Create bug report"],
        "about.reportHint": ["Packt die Logs (~/Library/Logs/EE4Mac) und Systemdaten in eine Zip-Datei auf dem Schreibtisch und zeigt sie im Finder. Nichts wird automatisch gesendet; hänge die Datei an ein GitHub-Issue oder eine Mail.", "Packs the logs (~/Library/Logs/ee-recomp*.log) and system info into a zip on your desktop and shows it in Finder. Nothing is sent automatically; attach the file to a GitHub issue or an email."],
        "about.reportDone": ["Fehlerbericht: %@", "Bug report: %@"],
        "about.reportFail": ["Fehlerbericht fehlgeschlagen: %@", "Bug report failed: %@"],
        "about.legal": ["EE4Mac enthält kein Spiel. Empire Earth und Zeitalter der Eroberungen gehören ihren Rechteinhabern; das Spiel stammt aus deiner eigenen Kopie.", "EE4Mac contains no game. Empire Earth and The Art of Conquest belong to their owners; the game comes from your own copy."],
        "upd.banner": ["Version %@ verfügbar", "Version %@ available"],
        "upd.beta": ["Beta", "Beta"],
        "about.newerBeta": ["Neue Beta-Version %@ verfügbar (installiert: %@).", "New beta version %@ available (installed: %@)."],
        "set.channel": ["Update-Kanal", "Update channel"],
        "set.channelStable": ["Stabil", "Stable"],
        "set.channelBeta": ["Beta", "Beta"],
        "set.channelHint": ["Beta bietet auch Vorabversionen zum Testen an (können Fehler haben). Wer auf einer Beta ist und „Stabil“ wählt, bekommt die nächste fertige Version, sobald sie erscheint.", "Beta also offers pre-release versions for testing (may contain bugs). If you are on a beta and pick Stable, you get the next final version as soon as it is released."],
        "upd.view": ["Ansehen", "View"],
        "set.autoCheck": ["Beim Start nach Updates suchen", "Check for updates on startup"],
        "set.autoCheckHint": ["Höchstens einmal am Tag, still im Hintergrund. Es wird nichts geladen oder installiert.", "At most once a day, quietly in the background. Nothing is downloaded or installed."],
        "about.logs": ["Logs zeigen", "Show logs"],
    ]
}
