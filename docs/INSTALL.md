# EE4Mac installieren – Schritt für Schritt

<p align="center"><b>Deutsch</b> · <a href="INSTALL.en.md">English</a></p>

Diese Anleitung führt dich vom Download bis zum ersten Spielstart. Alle Bilder stammen aus dem Setup und dem Launcher selbst
(automatisch erzeugt, `tools/make_guide_shots.sh`). Zeit: etwa 15 bis 45 Minuten, davon baut der Mac die meiste Zeit allein.

> **Was hier passiert:** EE4Mac ist kein fertiges Spiel zum Herunterladen. Du lädst ein kleines Setup-Programm, und das baut auf
> **deinem Mac** aus **deiner eigenen Kopie** von Empire Earth eine native App. Das Setup enthält weder Spieldateien noch
> NeoEE-Dateien noch Spielcode.

## 1. Das brauchst du

| | Woher |
|---|---|
| Mac mit **Apple Silicon** (M1 oder neuer), **macOS 14** oder neuer, 8 GB RAM (16 GB besser), **10 GB frei** | |
| **GOG-Installer** von *Empire Earth Gold Edition* (Grundspiel + Zeitalter der Eroberungen), Datei `setup_empire_earth_gold_….exe` | [gog.com/game/empire_earth_gold_edition](https://www.gog.com/game/empire_earth_gold_edition). Nach dem Kauf im GOG-Konto unter „Spiele“ → „Zusätzliche Downloads“ → Offline-Installer. Ein G2A-Key wird bei GOG eingelöst. |
| **`NeoEE_Setup.exe`** (NeoEE 2.0.0.5) | [www.neoee.net](https://www.neoee.net), unter Download. Lade sie selbst; EE4Mac lädt nichts aus dem Internet. |
| *optional, nur für Deutsch:* **`EmpireEarth_GerPatchV2.exe`** (German Patch V2) | Für deutsche Sprachausgabe und deutsche Kampagnen. Wer ihn hat (z. B. aus der Empire-Earth-Community), legt ihn in den Ordner Downloads. Ohne ihn bekommst du deutsche Menüs und Texte, aber englische Sprachausgabe. |

Lege die Dateien einfach in den Ordner **Downloads** (oder auf den Schreibtisch). Das Setup findet sie von selbst.
Du kannst sie auch später in das Setup-Fenster ziehen.

## 2. EE4Mac-Installer laden und öffnen

1. Lade **`EE4Mac-Installer.pkg`** von der [Release-Seite](https://github.com/sgitaize/EE4Mac/releases/latest).
2. Doppelklick auf das Paket. Weil EE4Mac nicht bei Apple notarisiert ist, blockiert macOS es beim ersten Mal:
   Im Dialog **„Fertig“** klicken, dann **Systemeinstellungen › Datenschutz & Sicherheit** öffnen, ganz nach unten scrollen und bei
   „EE4Mac-Installer.pkg“ auf **„Dennoch öffnen“** klicken (Passwort oder Touch ID).
3. Das Paket durchklicken. Es installiert nur das Programm **„EE4Mac Setup“** und startet es danach.

## 3. Das Setup

Das Setup spricht Deutsch, wenn dein Mac auf Deutsch eingestellt ist, sonst Englisch. Die Bilder hier sind deutsch;
die englischen Bilder siehst du in [INSTALL.en.md](INSTALL.en.md).

### Willkommen

<img src="img/setup-de-1-willkommen.png" width="640" alt="Setup: Willkommen">

Kurze Erklärung, was passiert. Mit **Fortfahren** weiter.

### Spieldateien

<img src="img/setup-de-2-dateien.png" width="640" alt="Setup: Spieldateien">

Das Setup sucht den GOG-Installer, `NeoEE_Setup.exe` und (bei Deutsch) den German Patch in Downloads, auf dem Schreibtisch und per
Spotlight und prüft jede Datei. Ein grüner Haken heißt: erkannt und passend. Was nicht gefunden wurde, ziehst du aus dem Finder in das
Fenster (oder **Wählen …**). **Erneut suchen** sucht noch einmal. Bei einer falschen Datei steht genau da, was nicht passt
(z. B. „Das ist ein GOG-Installer eines anderen Spiels“ oder „Das ist nicht NeoEE 2.0.0.5“).

**Spielsprache:** vorausgewählt nach deiner Systemsprache (Deutsch oder Englisch).

**Deutsch ohne German Patch:** Du bekommst deutsche Menüs und Texte, aber englische Sprachausgabe und englische Kampagnen. Das Setup
sagt das so, und du kannst trotzdem weitermachen.

<img src="img/setup-de-2b-ohne-patch.png" width="640" alt="Setup: Deutsch ohne German Patch">

Unten steht der Ordner, in den die vorbereiteten Spieldateien (rund 1,5 GB) kommen. Du musst nichts ändern.

### Voraussetzungen

<img src="img/setup-de-3-voraussetzungen.png" width="640" alt="Setup: Voraussetzungen">

Geprüft werden Apple Silicon, macOS-Version, Arbeitsspeicher, freier Speicher und die **Xcode Command Line Tools**
(Apples Compiler, kostenlos, rund 1 GB; das volle Xcode brauchst du nicht). Fehlen sie, erscheint ein Knopf:

<img src="img/setup-de-3b-xcode-fehlt.png" width="640" alt="Setup: Command Line Tools fehlen">

**Command Line Tools installieren** öffnet das Fenster von macOS. Bestätige dort die Installation. Danach geht das Setup von selbst weiter.
Ist zu wenig Speicher frei, sagt das Setup, wie viel fehlt.

### Ziel

<img src="img/setup-de-4-ziel.png" width="640" alt="Setup: Ziel">

`EE4Mac.app` kommt nach `/Programme` oder, wenn dort nicht geschrieben werden darf, nach `~/Programme`. Eine vorhandene App wird erst
ersetzt, wenn der Bau erfolgreich war. Mit **Bauen starten** geht es los.

### Bauen

<img src="img/setup-de-5-bauen.png" width="640" alt="Setup: Bauen">

Das dauert je nach Mac **15 bis 45 Minuten** (auf einem M-Prozessor mit 8 bis 12 Kernen etwa 15 bis 20 Minuten). Der Mac bleibt dabei wach, du kannst
nebenbei etwas anderes tun, aber nicht den Rechner zuklappen. **Abbrechen** ist jederzeit möglich, eine vorhandene App bleibt dann unverändert.
Unter „Log“ siehst du den Fortschritt im Detail.

### Fertig

<img src="img/setup-de-6-fertig.png" width="640" alt="Setup: Fertig">

**EE4Mac öffnen** startet den Launcher. Beim allerersten Start meldet macOS evtl., die App könne nicht geprüft werden (sie ist nur lokal
signiert): **Rechtsklick auf `EE4Mac.app` › Öffnen**, oder **Systemeinstellungen › Datenschutz & Sicherheit › „Dennoch öffnen“**.

## 4. Der Launcher

<img src="img/launcher-de-play.png" width="560" alt="Launcher: Spielen">

Hier wählst du **Empire Earth** oder **Zeitalter der Eroberungen** und klickst **Starten**. Bildschirm und Auflösung stellt der
Launcher selbst ein (auch Retina). Unter **Einstellungen** gibt es Vollbild/Fenster und weitere Optionen.

<img src="img/launcher-de-settings.png" width="560" alt="Launcher: Einstellungen">

**Mehrspieler** (Mac gegen Mac im LAN oder über Tailscale, im LAN auch mit Windows-PCs mit NeoEE):

<img src="img/launcher-de-mp.png" width="560" alt="Launcher: Mehrspieler">

Beim ersten Mehrspieler-Start fragt macOS nach dem **Zugriff auf das lokale Netzwerk**: bitte **erlauben**, sonst findet das Spiel keine
Mitspieler. (Später änderbar unter *Systemeinstellungen › Datenschutz & Sicherheit › Lokales Netzwerk › EE4Mac*.)

**Info & Updates** zeigt die Version und sucht auf Knopfdruck nach neuen Versionen (Stabil oder Beta wählbar):

<img src="img/launcher-de-about.png" width="560" alt="Launcher: Info und Updates">

## 5. Updates

Im Launcher **Info & Updates › Nach Updates suchen**. Gibt es eine neue Version, lädt der Launcher den Installer nach Downloads und prüft
die Prüfsumme. Beim Öffnen baut das Setup die App neu aus deinem Spiel. Spielstände und Einstellungen bleiben.

## 6. Hilfe, wenn etwas nicht klappt

- **Logs:** `~/Library/Logs/EE4Mac` (Setup: `setup.log`, Spiel und Launcher: weitere Dateien). Im Launcher: *Info & Updates › Logs zeigen*;
  im Setup bei einem Fehler **Log anzeigen**.
- **Fehlerbericht:** Launcher *Info & Updates › Fehlerbericht erstellen* legt ein Zip (Logs, Version, keine Spieldateien) auf den Schreibtisch.
  Hänge es an ein [Issue](https://github.com/sgitaize/EE4Mac/issues). Es wird nichts automatisch gesendet.
- **„Das ist nicht NeoEE 2.0.0.5“:** Es wird genau diese Version gebraucht. Lade `NeoEE_Setup.exe` neu von [neoee.net](https://www.neoee.net).
- **GOG-Installer wird nicht erkannt:** Es muss *Empire Earth Gold Edition* sein (nicht ein anderes GOG-Spiel). Bei zweiteiligen Installern
  (`.exe` plus `.bin`) müssen die `.bin`-Dateien im selben Ordner liegen. Alternativ geht auch ein bereits installierter GOG-Ordner.
- **Zu wenig Speicher:** Beim Bauen werden bis zu 10 GB gebraucht, danach bleiben etwa 2,5 GB belegt.
- **App lässt sich nicht öffnen („nicht verifiziert“, „beschädigt“):** Rechtsklick › Öffnen, oder *Systemeinstellungen › Datenschutz &
  Sicherheit › Dennoch öffnen*. Dasselbe gilt für das Installer-Paket (Schritt 2).
- **Keine Mitspieler im LAN:** *Lokales Netzwerk* für EE4Mac erlauben (siehe oben); beide Macs im selben Netz; im WLAN kann es einige
  Sekunden dauern, in der Spielliste einmal aktualisieren hilft.
- **Neu bauen:** Setup einfach noch einmal starten (nach `/Programme`: „EE4Mac Setup“). Das Setup ersetzt die App.
- **Deinstallieren:** `EE4Mac.app` und `EE4Mac Setup.app` in den Papierkorb. Spielstände und die vorbereiteten Spieldateien liegen in
  `~/Library/Application Support/EE4Mac` (bei Bedarf löschen). Dein GOG-Installer und `NeoEE_Setup.exe` werden nie verändert.

Weitere Sprachen (Spanisch, Französisch, Italienisch, Polnisch, Russisch u. a.) sind geplant. Sie hängen davon ab, dass der NeoEE-Sprachserver
wieder erreichbar ist. Derzeit gibt es **Deutsch und Englisch**.
