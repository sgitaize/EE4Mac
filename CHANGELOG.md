# Änderungen / Changelog

Die Versionsnummer steht in `VERSION` (eine Quelle). Release-Tag = `v` + Version. Der Abschnitt zur Version ist zugleich die
Release-Notiz auf GitHub (`release.yml`).

## [1.0.0] - Entwurf (Datum beim Release eintragen)

Erste öffentliche Version. First public release.

**Deutsch**

- **Eine App für beide Spiele:** `EE4Mac.app` startet Empire Earth und *Zeitalter der Eroberungen* (The Art of Conquest) nativ auf
  Apple Silicon (macOS 14+), ohne Wine, ohne Emulator, ohne Windows-VM. Gebaut wird sie von „EE4Mac Setup“ auf deinem eigenen Mac
  aus deiner eigenen Kopie des Spiels.
- **Setup:** GOG-Installer (oder -Ordner) als Besitznachweis + `NeoEE_Setup.exe` (vom Nutzer selbst von neoee.net geladen) +
  optional deutscher Patch (nur für deutsche Sprachausgabe; ohne ihn deutsche Menüs mit englischer Sprachausgabe); Sprachen Deutsch und
  Englisch (weitere Sprachen geplant, der NeoEE-Sprachserver ist derzeit nicht erreichbar). Das Setup findet die Dateien selbst
  (Downloads, Schreibtisch, Spotlight), nimmt Drag & Drop an, prüft Speicher und Command Line Tools (Knopf zum Installieren) und
  richtet sich nach der Systemsprache. Ausführliche Anleitung mit Bildern: `docs/INSTALL.md`. Dateien werden per SHA-256 geprüft, Bauzeit etwa 15 bis 45 Minuten.
- **Launcher:** Spielwahl, Bildschirm/Auflösung/Retina/Bildrate automatisch, Einstellungen, Mehrspieler (LAN und über Tailscale/VPN),
  Info & Updates (Suche gegen die GitHub-Releases, Prüfsumme des Pakets; Update-Kanal Stabil oder Beta für Vorabversionen), Fehlerbericht, hängendes Spiel beenden.
- **Mehrspieler:** Mac gegen Mac im LAN und über Tailscale, Grundspiel und Zeitalter der Eroberungen; Lockstep-Abgleich
  über mehrere 12-Minuten-Partien ohne Abweichung getestet. LAN-Suche zusätzlich per Unicast, weil WLAN Broadcasts verliert.
- **Musik:** nutzt die GS-Instrumente von macOS; keine Microsoft-Datei nötig.
- **Bekannte Einschränkungen:** NeoEE-Lobby/-Online-Dienste nicht nutzbar, Steam-Version ungetestet, nur Apple Silicon,
  nur Deutsch und Englisch, nicht signiert/notarisiert (siehe README).

**English**

- **One app for both games:** `EE4Mac.app` runs Empire Earth and The Art of Conquest natively on Apple Silicon (macOS 14+), no Wine,
  no emulator, no Windows VM. "EE4Mac Setup" builds it on your own Mac from your own copy of the game.
- **Setup:** GOG installer (or folder) as proof of ownership + `NeoEE_Setup.exe` (downloaded by you from neoee.net) + optional
  German patch (German voices only; without it German menus with English voices); German and English (more languages planned, the
  NeoEE language server is currently unreachable). The setup finds the files itself (Downloads, Desktop, Spotlight), accepts drag &
  drop, checks disk space and the Command Line Tools (button to install them) and follows the system language. Detailed guide with
  pictures: `docs/INSTALL.en.md`. Files are verified by SHA-256; building takes about 15 to 45 minutes.
- **Launcher:** game choice, automatic screen/resolution/Retina/frame rate, settings, multiplayer (LAN and over Tailscale/VPN),
  About & Updates (checks GitHub releases, verifies the package checksum; Stable or Beta update channel for pre-releases), bug report, quit a hung game.
- **Multiplayer:** Mac vs Mac over LAN and Tailscale, base game and Art of Conquest; lockstep verified over several 12-minute games
  with no divergence. LAN search also sent as unicast because Wi-Fi drops broadcasts.
- **Music:** uses macOS's GS instruments; no Microsoft file needed.
- **Known limitations:** NeoEE lobby/online services not usable, Steam version untested, Apple Silicon only, German and English
  only, not signed/notarized (see README).
