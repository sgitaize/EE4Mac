# Installing EE4Mac – step by step

<p align="center"><a href="INSTALL.md">Deutsch</a> · <b>English</b></p>

This guide takes you from the download to the first game start. All pictures come from the Setup and the Launcher themselves
(generated automatically by `tools/make_guide_shots.sh`). Time: about 15 to 45 minutes, most of it the Mac builds on its own.

> **What happens here:** EE4Mac is not a finished game to download. You get a small setup program, and it builds a native app on
> **your Mac** from **your own copy** of Empire Earth. The setup contains no game files, no NeoEE files and no game code.

## 1. What you need

| | Where |
|---|---|
| A Mac with **Apple Silicon** (M1 or later), **macOS 14** or newer, 8 GB RAM (16 GB better), **10 GB free** | |
| The **GOG installer** of *Empire Earth Gold Edition* (base game + The Art of Conquest), file `setup_empire_earth_gold_….exe` | [gog.com/game/empire_earth_gold_edition](https://www.gog.com/game/empire_earth_gold_edition). After buying, find it in your GOG account under “Games” → “Additional downloads” → offline installer. A G2A key is redeemed at GOG. |
| **`NeoEE_Setup.exe`** (NeoEE 2.0.0.5) | [www.neoee.net](https://www.neoee.net), under Download. Download it yourself; EE4Mac downloads nothing from the internet. |
| *optional, German only:* **`EmpireEarth_GerPatchV2.exe`** (German Patch V2) | For German voices and German campaigns. If you have it (for example from the Empire Earth community), put it in your Downloads folder. Without it you get German menus and texts but English voices. |

Just put the files in your **Downloads** folder (or on the Desktop). The setup finds them on its own.
You can also drag them into the setup window later.

## 2. Download and open the EE4Mac installer

1. Download **`EE4Mac-Installer.pkg`** from the [release page](https://github.com/sgitaize/EE4Mac/releases/latest).
2. Double-click the package. Because EE4Mac is not notarised by Apple, macOS blocks it the first time:
   click **“Done”** in the dialog, open **System Settings › Privacy & Security**, scroll to the bottom and click **“Open Anyway”**
   next to “EE4Mac-Installer.pkg” (password or Touch ID).
3. Click through the package. It only installs the program **“EE4Mac Setup”** and starts it.

## 3. The Setup

The setup speaks German if your Mac is set to German, otherwise English.

### Welcome

<img src="img/setup-en-1-willkommen.png" width="640" alt="Setup: Welcome">

A short explanation of what happens. **Continue**.

### Game files

<img src="img/setup-en-2-dateien.png" width="640" alt="Setup: Game files">

The setup looks for the GOG installer, `NeoEE_Setup.exe` and (for German) the German Patch in Downloads, on the Desktop and via
Spotlight, and checks each file. A green tick means: recognised and matching. Drag anything that was not found from the Finder into the
window (or **Choose …**). **Search again** searches once more. For a wrong file the setup says exactly what does not fit
(for example “This is a GOG installer for a different game” or “This is not NeoEE 2.0.0.5”).

**Game language:** preselected from your system language (German or English).

**German without the German Patch:** you get German menus and texts but English voices and English campaigns. The setup says so, and you
can go on anyway.

<img src="img/setup-en-2b-ohne-patch.png" width="640" alt="Setup: German without the German Patch">

At the bottom is the folder for the prepared game files (about 1.5 GB). You do not need to change it.

### Requirements

<img src="img/setup-en-3-voraussetzungen.png" width="640" alt="Setup: Requirements">

The setup checks Apple Silicon, macOS version, memory, free disk space and the **Xcode Command Line Tools**
(Apple's compiler, free, about 1 GB; full Xcode is not needed). If they are missing, a button appears:

<img src="img/setup-en-3b-xcode-fehlt.png" width="640" alt="Setup: Command Line Tools missing">

**Install Command Line Tools** opens the macOS window. Confirm the installation there. The setup then continues on its own.
If too little space is free, the setup tells you how much is missing.

### Target

<img src="img/setup-en-4-ziel.png" width="640" alt="Setup: Target">

`EE4Mac.app` goes to `/Applications` or, if that is not writable, to `~/Applications`. An existing app is only replaced once the
build succeeded. **Start building** begins.

### Build

<img src="img/setup-en-5-bauen.png" width="640" alt="Setup: Build">

This takes **15 to 45 minutes** depending on your Mac (about 15 to 20 minutes on an M-series chip with 8 to 12 cores). The Mac stays awake; you can
do something else but should not close the lid. **Cancel** is possible at any time and leaves an existing app unchanged.
The “Log” shows the details.

### Done

<img src="img/setup-en-6-fertig.png" width="640" alt="Setup: Done">

**Open EE4Mac** starts the launcher. On the very first start macOS may say the app cannot be verified (it is only signed locally):
**right-click `EE4Mac.app` › Open**, or **System Settings › Privacy & Security › “Open Anyway”**.

## 4. The Launcher

<img src="img/launcher-en-play.png" width="560" alt="Launcher: Play">

Pick **Empire Earth** or **The Art of Conquest** and click **Start**. The launcher sets screen and resolution itself (Retina too).
**Settings** has full screen/windowed and more options.

<img src="img/launcher-en-settings.png" width="560" alt="Launcher: Settings">

**Multiplayer** (Mac against Mac on a LAN or over Tailscale; on a LAN also with Windows PCs running NeoEE):

<img src="img/launcher-en-mp.png" width="560" alt="Launcher: Multiplayer">

On the first multiplayer start macOS asks for **local network access**: please **allow** it, otherwise the game finds no other players.
(Changeable later under *System Settings › Privacy & Security › Local Network › EE4Mac*.)

**Info & Updates** shows the version and checks for new versions on demand (Stable or Beta selectable):

<img src="img/launcher-en-about.png" width="560" alt="Launcher: Info and updates">

## 5. Updates

In the launcher **Info & Updates › Check for updates**. If a new version exists, the launcher downloads the installer to Downloads and
verifies the checksum. Opening it makes the setup rebuild the app from your game. Saved games and settings are kept.

## 6. Help if something goes wrong

- **Logs:** `~/Library/Logs/EE4Mac` (setup: `setup.log`, plus further files for game and launcher). In the launcher: *Info & Updates › Show logs*;
  in the setup after an error **Show log**.
- **Bug report:** launcher *Info & Updates › Create bug report* puts a zip (logs, version, no game files) on the Desktop.
  Attach it to an [issue](https://github.com/sgitaize/EE4Mac/issues). Nothing is sent automatically.
- **“This is not NeoEE 2.0.0.5”:** exactly this version is required. Download `NeoEE_Setup.exe` again from [neoee.net](https://www.neoee.net).
- **GOG installer not recognised:** it must be *Empire Earth Gold Edition* (not another GOG game). For two-part installers
  (`.exe` plus `.bin`) the `.bin` files must be in the same folder. An already installed GOG folder works too.
- **Not enough space:** building needs up to 10 GB, afterwards about 2.5 GB stay in use.
- **App will not open (“unverified”, “damaged”):** right-click › Open, or *System Settings › Privacy & Security › Open Anyway*.
  The same goes for the installer package (step 2).
- **No players on the LAN:** allow *Local Network* for EE4Mac (see above); both Macs on the same network; on Wi-Fi it can take a few
  seconds, refreshing the game list once helps.
- **Rebuild:** just start the setup again (“EE4Mac Setup” in `/Applications`). It replaces the app.
- **Uninstall:** move `EE4Mac.app` and `EE4Mac Setup.app` to the Trash. Saved games and the prepared game files live in
  `~/Library/Application Support/EE4Mac` (delete if you like). Your GOG installer and `NeoEE_Setup.exe` are never modified.

More languages (Spanish, French, Italian, Polish, Russian and others) are planned. They depend on the NeoEE language server being reachable again.
Currently **German and English** are available.
