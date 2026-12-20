<p align="center"><img src="art/banner.png" alt="EE4Mac – Empire Earth nativ auf dem Mac" width="100%"></p>

<p align="center"><b>Deutsch</b> · <a href="README.en.md">English</a></p>

# EE4Mac

**Empire Earth nativ auf dem Mac.** EE4Mac lässt *Empire Earth* und *Empire Earth: Zeitalter der Eroberungen* (The Art of Conquest)
auf Apple-Silicon-Macs laufen, ohne Emulator, ohne Wine und ohne Windows-VM. Die Spielprogramme werden auf deinem eigenen Mac aus
deiner eigenen Kopie des Spiels statisch nach ARM64 übersetzt und gegen eine eigene Windows-Laufzeit gelinkt. Heraus kommt **eine App**,
`EE4Mac.app`, in der du beim Start das Spiel wählst.

> **Dieses Repo enthält nur eigenen Code.** Weder Spieldateien noch NeoEE-Dateien noch übersetzter Spielcode werden verteilt.
> Du brauchst eine eigene, rechtmäßig erworbene Kopie von Empire Earth (siehe [Was du brauchst](#was-du-brauchst)).

> **Hinweis zur Entstehung:** EE4Mac ist zu großen Teilen mit KI-Unterstützung entstanden (Claude von Anthropic). Ziel war von
> Anfang an nur eins: dass das Spiel auf dem Mac läuft, und zwar gut. Der Code kann Fehler enthalten.

## Inhalt

- [Was du brauchst](#was-du-brauchst)
- [Installation](#installation)
- [Mehrspieler](#mehrspieler)
- [Was geht, was nicht](#was-geht-was-nicht)
- [Aufbau](#aufbau)
- [Bauen (Entwickler)](#bauen-entwickler)
- [Danke](#danke)
- [Lizenz](#lizenz)
- [Rechtliches und Kontakt](#rechtliches-und-kontakt)

## Was du brauchst

| | |
|---|---|
| **Mac** | Apple Silicon (M1 oder neuer). Intel-Macs werden nicht unterstützt. |
| **macOS** | 14 Sonoma oder neuer |
| **Arbeitsspeicher** | mindestens 8 GB, 16 GB empfohlen |
| **Speicherplatz** | rund 10 GB frei während des Bauens; danach belegen App und Spieldateien etwa 2,5 GB |
| **Xcode Command Line Tools** | zum Übersetzen auf deinem Mac. Das Setup prüft das und installiert sie auf Knopfdruck (`xcode-select --install`). Das volle Xcode ist nicht nötig. |
| **GOG-Version** | der GOG-Installer `setup_empire_earth_gold_….exe` (oder ein installierter GOG-Ordner) als Nachweis, dass du das Spiel besitzt. Ein G2A-Key wird bei GOG eingelöst, den Installer lädst du dann dort. |
| **NeoEE** | `NeoEE_Setup.exe` (NeoEE 2.0.0.5), **von dir selbst** geladen von [neoee.net](https://www.neoee.net). EE4Mac lädt nichts herunter. |
| **Deutscher Patch** (optional, nur für Deutsch) | `EmpireEarth_GerPatchV2.exe` für deutsche Sprachausgabe und Kampagnen. Wer ihn hat (z. B. aus der Empire-Earth-Community), legt ihn in Downloads; hier gibt es keinen Download-Link. Ohne ihn: deutsche Menüs und Texte, englische Sprachausgabe. |

Das Setup sucht die Dateien selbst (Downloads, Schreibtisch, Spotlight; sonst per Drag & Drop), prüft sie und sagt dir genau, was fehlt oder
nicht passt. Sprachen: **Deutsch und Englisch** (Menüs und Spiel; vorausgewählt nach der Systemsprache). Weitere Sprachen sind geplant
(der NeoEE-Sprachserver ist derzeit nicht erreichbar). Die **Steam-Version** ist **ungetestet**; unterstützt wird zunächst der Weg über GOG.

## Installation

**Ausführliche Anleitung mit Bildern: [docs/INSTALL.md](docs/INSTALL.md)** (Kurzfassung hier).

1. **`EE4Mac-Installer.pkg`** aus den [Releases](https://github.com/sgitaize/EE4Mac/releases) laden.
2. **Doppelklick auf das Paket.** Weil EE4Mac nicht bei Apple notarisiert ist (bewusst – siehe unten), blockiert macOS das Paket
   beim ersten Öffnen. Dann:
   1. Im Dialog **„Fertig“** klicken (nicht „In den Papierkorb legen“).
   2. **Systemeinstellungen › Datenschutz & Sicherheit** öffnen und ganz nach unten scrollen.
   3. Bei der Meldung zu „EE4Mac-Installer.pkg“ auf **„Dennoch öffnen“** klicken und mit Passwort bzw. Touch ID bestätigen.
   4. Das Paket öffnet sich, durchklicken. Es installiert nur das Programm **„EE4Mac Setup“** nach `/Programme`.
3. **EE4Mac Setup** startet danach von selbst:
   1. Spieldateien wählen: GOG-Installer, `NeoEE_Setup.exe`, Sprache, optional deutscher Patch (Dateien aus `~/Downloads` werden
      vorgeschlagen und geprüft).
   2. Voraussetzungen – fehlen die Command Line Tools, installiert das Setup sie auf Knopfdruck.
   3. Ziel wählen (`/Programme` oder `~/Programme`).
   4. **Bauen.** Das dauert je nach Mac etwa 15 bis 45 Minuten, der Mac bleibt dabei wach. Abbrechen geht jederzeit.
4. Am Ende **„EE4Mac öffnen“**. Es entsteht `EE4Mac.app` – sie wurde auf deinem Mac gebaut und startet ohne weitere Rückfrage.
5. Beim ersten Start fragt macOS nach dem **Zugriff auf das lokale Netzwerk**. Für den Mehrspieler-Modus bitte erlauben.

**Warum nicht signiert/notarisiert?** EE4Mac ist ein Hobbyprojekt, und du sollst selbst entscheiden, ob du ihm vertraust: Der
komplette Quellcode liegt hier, das Paket wird von GitHub Actions aus genau diesem Code gebaut. Mit „Dennoch öffnen“ triffst du
diese Entscheidung einmal bewusst.

**Updates:** Im Launcher unter **Info › Nach Updates suchen**. Gefunden wird das neueste GitHub-Release; der Launcher lädt
`EE4Mac-Installer.pkg` nach `~/Downloads` und prüft die Prüfsumme. Beim Öffnen des Pakets baut das Setup die App neu aus deinem
Spiel (wie bei der Erstinstallation). Spielstände und Einstellungen bleiben erhalten. Die Versionsnummer steht im Launcher unter
**Info** und in der App-Info im Finder.

**Beta-Kanal:** Unter **Einstellungen › Info & Updates › Update-Kanal** lässt sich zwischen *Stabil* (Standard) und *Beta* wählen.
*Stabil* bietet nur fertige Releases an. *Beta* bietet zusätzlich Vorabversionen (z. B. `1.1.0-beta.2`) zum frühen Testen an; sie sind in
der Leiste und auf der Info-Seite als „Beta“ gekennzeichnet. Wer auf einer Beta ist und zu *Stabil* zurückwechselt, bekommt die nächste fertige
Version, sobald sie erscheint (`1.1.0` ist neuer als `1.1.0-beta.2`). Beta-Releases entstehen aus dem Branch `beta` per Tag
`vX.Y.Z-beta.N` (bzw. `-rc.N`) und sind auf GitHub als *Pre-release* markiert; normale Tags `vX.Y.Z` sind stabile Releases.

**Daten und Logs:** Spielstände und Einstellungen unter `~/Library/Application Support/EE4Mac/ee` (Zeitalter der Eroberungen: `…/aoc`),
Logs unter `~/Library/Logs/EE4Mac`. Deinstallieren: `EE4Mac.app` und `EE4Mac Setup.app` in den Papierkorb, bei Bedarf die beiden
Ordner dazu (der Ordner `…/EE4Mac/Spiel` enthält die vorbereiteten Spieldateien). Dein GOG-Installer und `NeoEE_Setup.exe` werden nicht verändert.

## Mehrspieler

- **LAN:** Mac gegen Mac im selben Netz. Im Launcher unter **Mehrspieler** Spiel eröffnen bzw. dem Spiel im LAN beitreten. Die Suche
  schickt zusätzlich gezielte Anfragen an das Teilnetz, weil WLAN Broadcasts gern verliert.
- **Tailscale/VPN:** Der Launcher hat eine Karte „Über Tailscale/VPN spielen“. Der Gastgeber nennt seine Tailscale-Adresse
  (100.x.y.z), die Mitspieler tragen sie ein und treten bei. So spielst du auch mit Freunden außerhalb deines Netzes.
- **Mit Windows-Spielern (NeoEE):** Mac und Windows-PC spielen zusammen über die LAN-Liste, der Mac kann eröffnen oder beitreten.
  Der Windows-PC braucht dasselbe NeoEE (Hauptmenü oben links: Grundspiel v2.00.3750, Zeitalter der Eroberungen v1.00.7590). Im Spiel heißt das Menü *Multiplayer → Andere Multiplayer → LAN*.
- Grundspiel und Zeitalter der Eroberungen sind je über LAN und Tailscale getestet, dazu Mac gegen Windows (mehrere Partien, Spielstand beider Seiten blieb synchron).
- **Windows-PC mit VPN-Programm** (z. B. CyberGhost, OpenVPN): Meldet der Windows-Host „Sie befinden sich nicht im selben Subnetz
  wie der Spielleiter“, hat Empire Earth dort die Adresse des VPN-Adapters genommen. Prüfen unter *Optionen → Erweiterte
  Netzwerk-Optionen → Lokale Adresse* (muss die Heimnetz-Adresse sein, z. B. 192.168.x.x). Abhilfe: den VPN-Adapter in den
  Windows-Netzwerkverbindungen deaktivieren und das Spiel neu starten. Das betrifft Windows-Mitspieler untereinander genauso.
- **Nicht möglich:** die Lobby und die Online-Dienste von NeoEE (der Dienst wird absichtlich nicht angesprochen).

## Was geht, was nicht

**Geht:**
- Empire Earth und Zeitalter der Eroberungen: Kampagnen, Gefechte, Speichern und Laden
- Mehrspieler Mac ↔ Mac über LAN oder Tailscale, Mac ↔ Windows (NeoEE) über LAN
- Launcher mit automatischer Bildschirm-/Auflösungswahl (Retina), Einstellungen, Updater, Fehlerbericht
- Musik über die GS-Instrumente von macOS (keine Microsoft-Datei nötig)

**Geht nicht / Grenzen:**
- Nur Apple Silicon, nur macOS 14+
- **NeoEE-Lobby und Online-Dienste** sind nicht nutzbar
- **Steam-Version** ungetestet (offizielle Unterstützung: GOG)
- Nur Deutsch und Englisch
- Nicht signiert und nicht notarisiert (siehe [Installation](#installation))

**Fehler melden:** im Launcher unter *Info & Updates* → *Fehlerbericht erstellen*. EE4Mac legt ein Diagnose-Paket (Logs, Version,
keine Spieldateien) auf den Schreibtisch; hänge es an ein [Issue](https://github.com/sgitaize/EE4Mac/issues) oder eine Mail an
[kontakt@simongutjahr.de](mailto:kontakt@simongutjahr.de). Hochgeladen wird nichts automatisch.

## Aufbau

| Ordner | Inhalt |
|---|---|
| `VERSION` | die Versionsnummer (einzige Quelle für Kit, Setup, App, Updater und Release-Tag) |
| `src/` | Host-Programm, Fixes und native Ersatzfunktionen |
| `launcher/` | SwiftUI-Launcher (Spielwahl, Einstellungen, Mehrspieler, Updater) |
| `installer/` | Setup-App und Paket: baut die App auf dem Mac des Nutzers aus seinen eigenen Dateien |
| `patches/` | Änderungen an [pcrecomp](https://github.com/sp00nznet/pcrecomp) (Basis `ef3f0da`) und [dmusic](https://github.com/GothicKit/dmusic) (Basis `b73b270`) |
| `tools/` | Bauwerkzeuge (Bibliotheken, Kit, Installer, CI) und Prüfungen |
| `tests/` | Test des Updaters mit Fake-Release-JSON |
| `analysis/seeds/` | Adresslisten für den Lifter (keine Spielinhalte) |
| `art/` | Banner und Logo |

## Bauen (Entwickler)

Voraussetzungen: Apple-Silicon-Mac, macOS 14+, Xcode-Kommandozeilenwerkzeuge, Homebrew mit `cmake ninja pkgconf python@3.12`.

1. Kit und Installer bauen (holt pcrecomp und dmusic in festen Versionen samt Patch, richtet die Python-Umgebung ein, baut die
   Laufzeit-Bibliotheken SDL, FreeType und LGPL-ffmpeg aus gepinnten, geprüften Quellen) – genau wie die CI:
   `tools/ci_kit.sh` → `build/kit/` und `build/release/` (`EE4Mac-Installer.pkg`, `EE4Mac-Kit-<version>.zip`).
2. Die App aus deinem eigenen Spiel bauen – das ist der Schritt, den sonst das Setup ausführt:
   `build/kit/build.sh --gog <GOG-Installer.exe> --neoee <NeoEE_Setup.exe> --lang de [--german-patch <GerPatch.exe>] ~/Applications/EE4Mac.app`
3. Updater testen (ohne Netz, mit Fake-Release-JSON): `tests/update_test.sh`. Quelle der Release-Abfrage überschreiben:
   `EE4MAC_UPDATE_API=<datei-oder-url>`; Launcher-CLI: `build/launcher --check-update [--installed X.Y.Z] [--download]`.
4. **Release:** `VERSION` und `CHANGELOG.md` anpassen, committen, Tag `vX.Y.Z` pushen – `release.yml` prüft Tag = `VERSION`,
   baut und legt das GitHub-Release mit `EE4Mac-Installer.pkg` und `EE4Mac-Kit-<version>.zip` an.

## Danke

- **[pcrecomp](https://github.com/sp00nznet/pcrecomp)** (sp00nznet) – Lifter und Laufzeit, auf denen EE4Mac aufbaut.
- **[dmusic](https://github.com/GothicKit/dmusic)** (GothicKit) und TinySoundFont – DirectMusic-Wiedergabe.
- **[NeoEE](https://www.neoee.net)** und dreXmod – die Community-Weiterentwicklung, deren Spielstand EE4Mac zugrunde liegt.
  EE4Mac ist nicht mit NeoEE verbunden und enthält keine NeoEE-Dateien.
- **SDL, FreeType, FFmpeg, Capstone, pefile, innoextract** – siehe [Lizenz](#lizenz).
- **Stainless Steel Studios** für Empire Earth.

## Lizenz

Der eigene Code steht unter der **MIT-Lizenz** (`LICENSE`). Fremde Teile behalten ihre Lizenzen:

| Teil | Lizenz | Wie eingebunden |
|---|---|---|
| pcrecomp (Lifter, Laufzeit-Header) | MIT | geholt + `patches/` |
| dmusic, TinySoundFont | MIT | geholt + `patches/`, fest in die Laufzeit gebaut |
| SDL3 / sdl2-compat / SDL2_ttf | zlib | `tools/build_deps.sh`, dynamisch |
| FreeType | FreeType License (FTL) | `tools/build_deps.sh`, dynamisch |
| FFmpeg (nur LGPL-Teile) | LGPL 2.1 | `tools/build_deps.sh`, dynamisch |
| innoextract | zlib | `tools/build_innoextract.sh`, als Programm im Kit |
| Capstone, pefile (Lifter) | BSD, MIT | per pip |

## Rechtliches und Kontakt

Empire Earth und Empire Earth: Zeitalter der Eroberungen sind Marken bzw. Werke der jeweiligen Rechteinhaber. EE4Mac ist ein
unabhängiges, nicht-kommerzielles Fanprojekt und weder mit den Rechteinhabern des Spiels noch mit GOG, Steam, dem NeoEE-Team oder
dreXmod verbunden. Alle Marken und Produktnamen gehören ihren jeweiligen Inhabern.

- Das Repo und die Releases enthalten **nichts vom Spiel**: keine Spieldateien, keine NeoEE-Dateien, keinen übersetzten Spielcode,
  keine fertige Spiel-App. Der Bau läuft auf deinem Mac, aus deiner eigenen, rechtmäßig erworbenen Kopie. Die gebaute App ist nur für
  den eigenen Gebrauch und darf nicht weitergegeben werden.
- `NeoEE_Setup.exe` lädst du selbst von der Seite des NeoEE-Teams; EE4Mac verlinkt nur dorthin.
- EE4Mac umgeht keinen Kopierschutz. Der Besitz des Spiels wird über den GOG-Installer belegt.
- Die Dateien unter `src/` ersetzen einzelne Spielfunktionen durch eigene Implementierungen, damit das Spiel auf dem Mac läuft
  (Leistung, Fehlerbehebung, Mac-Anbindung). Sie funktionieren nur zusammen mit dem Original.

**Kontakt:** Simon Gutjahr · [kontakt@simongutjahr.de](mailto:kontakt@simongutjahr.de)
Rechteinhaber mit Einwänden erreichen mich per Mail oder über ein Issue in diesem Repo. Ich reagiere umgehend.
