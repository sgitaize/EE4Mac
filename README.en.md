<p align="center"><img src="art/banner.png" alt="EE4Mac – Empire Earth running natively on the Mac" width="100%"></p>

<p align="center"><a href="README.md">Deutsch</a> · <b>English</b></p>

# EE4Mac

**Empire Earth, native on the Mac.** EE4Mac runs *Empire Earth* and *Empire Earth: The Art of Conquest* on Apple Silicon Macs,
with no emulator, no Wine and no Windows VM. The game programs are statically translated to ARM64 on your own Mac, from your own
copy of the game, and linked against our own Windows runtime. The result is **one app**, `EE4Mac.app`, where you pick the game at launch.

> **This repository contains our own code only.** No game files, no NeoEE files and no translated game code are distributed.
> You need your own lawfully acquired copy of Empire Earth (see [What you need](#what-you-need)).

> **Note on how it was made:** EE4Mac was largely built with AI assistance (Claude by Anthropic). The goal was always one thing: make the
> game run on the Mac, and run well. The code may contain bugs.

## Contents

- [What you need](#what-you-need)
- [Installation](#installation)
- [Multiplayer](#multiplayer)
- [What works, what does not](#what-works-what-does-not)
- [Layout](#layout)
- [Building (developers)](#building-developers)
- [Thanks](#thanks)
- [License](#license)
- [Legal and contact](#legal-and-contact)

## What you need

| | |
|---|---|
| **Mac** | Apple Silicon (M1 or later). Intel Macs are not supported. |
| **macOS** | 14 Sonoma or later |
| **Memory** | 8 GB minimum, 16 GB recommended |
| **Disk space** | about 10 GB free while building; afterwards the app and game files take about 2.5 GB |
| **Xcode Command Line Tools** | to compile on your Mac. The setup checks for them and installs them on request (`xcode-select --install`). Full Xcode is not needed. |
| **GOG version** | the GOG installer `setup_empire_earth_gold_….exe` (or an installed GOG folder) as proof that you own the game. A G2A key is redeemed at GOG; you then download the installer there. |
| **NeoEE** | `NeoEE_Setup.exe` (NeoEE 2.0.0.5), **downloaded by you** from [neoee.net](https://www.neoee.net). EE4Mac downloads nothing. |
| **German patch** (optional, German only) | `EmpireEarth_GerPatchV2.exe` for German voices and campaigns. If you have it (e.g. from the Empire Earth community) put it in Downloads; there is no download link here. Without it: German menus and texts, English voices. |

The setup looks for the files itself (Downloads, Desktop, Spotlight; otherwise drag & drop), verifies them and tells you exactly what is missing
or wrong. Languages: **German and English** (menus and game; preselected from the system language). More languages are planned
(the NeoEE language server is currently unreachable). The
**Steam version** is **untested**; the supported route is GOG.

## Installation

**Detailed guide with pictures: [docs/INSTALL.en.md](docs/INSTALL.en.md)** (short version here).

1. Download **`EE4Mac-Installer.pkg`** from the [Releases](https://github.com/sgitaize/EE4Mac/releases).
2. **Double-click the package.** EE4Mac is deliberately not notarized by Apple (see below), so macOS blocks it on first open. Then:
   1. Click **"Done"** in the dialog (not "Move to Trash").
   2. Open **System Settings › Privacy & Security** and scroll to the bottom.
   3. Next to the message about "EE4Mac-Installer.pkg" click **"Open Anyway"** and confirm with your password or Touch ID.
   4. The package opens; click through. It only installs the program **"EE4Mac Setup"** into `/Applications`.
3. **EE4Mac Setup** starts by itself:
   1. Choose the game files: GOG installer, `NeoEE_Setup.exe`, language, optional German patch (files in `~/Downloads` are
      suggested and checked).
   2. Requirements – if the Command Line Tools are missing, the setup installs them on request.
   3. Choose the target (`/Applications` or `~/Applications`).
   4. **Build.** This takes about 15 to 45 minutes depending on your Mac; the Mac stays awake. You can cancel at any time.
4. At the end click **"Open EE4Mac"**. This creates `EE4Mac.app`, built on your Mac, which starts without further prompts.
5. On first launch macOS asks for **local network access**. Please allow it for multiplayer.

**Why not signed/notarized?** EE4Mac is a hobby project and you should decide yourself whether to trust it: the complete source is here,
and the package is built by GitHub Actions from exactly this code. "Open Anyway" makes that decision a conscious, one-time choice.

**Updates:** In the launcher under **Info › Check for updates**. It finds the latest GitHub release, downloads `EE4Mac-Installer.pkg`
to `~/Downloads` and verifies its checksum. Opening the package makes the setup rebuild the app from your game (as on first install).
Saved games and settings are kept. The version number is shown in the launcher under **Info** and in the app's Finder info.

**Beta channel:** Under **Settings › Info & Updates › Update channel** you can choose between *Stable* (default) and *Beta*. *Stable*
only offers finished releases. *Beta* also offers pre-releases (for example `1.1.0-beta.2`) for early testing; they are marked "Beta" in
the update bar and on the Info page. If you are on a beta and switch back to *Stable*, you get the next final version as soon as it is
released (`1.1.0` is newer than `1.1.0-beta.2`). Beta releases are built from the `beta` branch by tags `vX.Y.Z-beta.N` (or `-rc.N`) and
are marked as *Pre-release* on GitHub; regular `vX.Y.Z` tags are stable releases.

**Data and logs:** saved games and settings in `~/Library/Application Support/EE4Mac/ee` (Art of Conquest: `…/aoc`), logs in
`~/Library/Logs/EE4Mac`. To uninstall, move `EE4Mac.app` and `EE4Mac Setup.app` to the Trash, plus the two folders if you like (the
folder `…/EE4Mac/Spiel` holds the prepared game files). Your GOG installer and `NeoEE_Setup.exe` are never modified.

## Multiplayer

- **LAN:** Mac against Mac on the same network. In the launcher under **Multiplayer**, host a game or join one on the LAN. The search
  additionally sends targeted requests across the subnet because Wi-Fi tends to lose broadcasts.
- **Tailscale/VPN:** the launcher has a card "Play over Tailscale/VPN". The host shares their Tailscale address (100.x.y.z), the others
  enter it and join. This lets you play with friends outside your network.
- **With Windows players (NeoEE):** a Mac and a Windows PC play together through the LAN list; the Mac can host or join.
  The Windows PC needs the same NeoEE (main menu, top left: base game v2.00.3750, The Art of Conquest v1.00.7590). In the game the menu is *Multiplayer → Other Multiplayer → LAN*.
- The base game and The Art of Conquest were each tested over LAN and Tailscale, and Mac against Windows (several games, both sides stayed in sync).
- **Windows PC with a VPN program** (e.g. CyberGhost, OpenVPN): if the Windows host says the player is "not in the same subnet as
  the host", Empire Earth picked the VPN adapter's address there. Check *Options → Advanced network options → Local address* (it must
  be the home network address, e.g. 192.168.x.x). Fix: disable the VPN adapter in Windows' network connections and restart the game.
  This affects Windows players among themselves just the same.
- **Not possible:** NeoEE's lobby and online services (the service is deliberately not contacted).

## What works, what does not

**Works:**
- Empire Earth and The Art of Conquest: campaigns, skirmish, saving and loading
- Multiplayer Mac ↔ Mac over LAN or Tailscale, Mac ↔ Windows (NeoEE) over LAN
- Launcher with automatic screen/resolution choice (Retina), settings, updater, bug report
- Music through macOS's GS instruments (no Microsoft file needed)

**Does not work / limits:**
- Apple Silicon and macOS 14+ only
- **NeoEE lobby and online services** are not usable
- **Steam version** untested (supported route: GOG)
- German and English only
- Not signed and not notarized (see [Installation](#installation))

**Reporting bugs:** in the launcher under *About & Updates* → *Create bug report*. EE4Mac puts a diagnostics zip (logs, version, no game
files) on your desktop; attach it to an [issue](https://github.com/sgitaize/EE4Mac/issues) or an email to
[kontakt@simongutjahr.de](mailto:kontakt@simongutjahr.de). Nothing is uploaded automatically.

## Layout

| Folder | Contents |
|---|---|
| `VERSION` | the version number (single source for kit, setup, app, updater and release tag) |
| `src/` | host program, fixes and native replacement functions |
| `launcher/` | SwiftUI launcher (game choice, settings, multiplayer, updater) |
| `installer/` | setup app and package: builds the app on the user's Mac from their own files |
| `patches/` | changes to [pcrecomp](https://github.com/sp00nznet/pcrecomp) (base `ef3f0da`) and [dmusic](https://github.com/GothicKit/dmusic) (base `b73b270`) |
| `tools/` | build tools (libraries, kit, installer, CI) and checks |
| `tests/` | updater test with fake release JSON |
| `analysis/seeds/` | address lists for the lifter (no game content) |
| `art/` | banner and logo |

## Building (developers)

Requirements: Apple Silicon Mac, macOS 14+, Xcode command line tools, Homebrew with `cmake ninja pkgconf python@3.12`.

1. Build kit and installer (fetches pcrecomp and dmusic at pinned versions plus patch, sets up the Python environment, builds the runtime
   libraries SDL, FreeType and LGPL ffmpeg from pinned, verified sources) – exactly like CI:
   `tools/ci_kit.sh` → `build/kit/` and `build/release/` (`EE4Mac-Installer.pkg`, `EE4Mac-Kit-<version>.zip`).
2. Build the app from your own game – the step the setup normally runs:
   `build/kit/build.sh --gog <GOG installer.exe> --neoee <NeoEE_Setup.exe> --lang en [--german-patch <GerPatch.exe>] ~/Applications/EE4Mac.app`
3. Test the updater (offline, with fake release JSON): `tests/update_test.sh`. Override the release source:
   `EE4MAC_UPDATE_API=<file-or-url>`; launcher CLI: `build/launcher --check-update [--installed X.Y.Z] [--download]`.
4. **Release:** adjust `VERSION` and `CHANGELOG.md`, commit, push tag `vX.Y.Z` – `release.yml` checks tag = `VERSION`, builds and
   creates the GitHub release with `EE4Mac-Installer.pkg` and `EE4Mac-Kit-<version>.zip`.

## Thanks

- **[pcrecomp](https://github.com/sp00nznet/pcrecomp)** (sp00nznet) – the lifter and runtime EE4Mac builds on.
- **[dmusic](https://github.com/GothicKit/dmusic)** (GothicKit) and TinySoundFont – DirectMusic playback.
- **[NeoEE](https://www.neoee.net)** and dreXmod – the community continuation whose game state EE4Mac is based on.
  EE4Mac is not affiliated with NeoEE and contains no NeoEE files.
- **SDL, FreeType, FFmpeg, Capstone, pefile, innoextract** – see [License](#license).
- **Stainless Steel Studios** for Empire Earth.

## License

Our own code is under the **MIT License** (`LICENSE`). Third-party parts keep their licenses:

| Part | License | How included |
|---|---|---|
| pcrecomp (lifter, runtime headers) | MIT | fetched + `patches/` |
| dmusic, TinySoundFont | MIT | fetched + `patches/`, built into the runtime |
| SDL3 / sdl2-compat / SDL2_ttf | zlib | `tools/build_deps.sh`, dynamic |
| FreeType | FreeType License (FTL) | `tools/build_deps.sh`, dynamic |
| FFmpeg (LGPL parts only) | LGPL 2.1 | `tools/build_deps.sh`, dynamic |
| innoextract | zlib | `tools/build_innoextract.sh`, as a program in the kit |
| Capstone, pefile (lifter) | BSD, MIT | via pip |

## Legal and contact

Empire Earth and Empire Earth: The Art of Conquest are trademarks or works of their respective owners. EE4Mac is an independent,
non-commercial fan project, not affiliated with the rights holders of the game, GOG, Steam, the NeoEE team or dreXmod. All trademarks
and product names belong to their respective owners.

- The repo and the releases contain **nothing from the game**: no game files, no NeoEE files, no translated game code, no finished game
  app. The build runs on your Mac, from your own lawfully acquired copy. The built app is for your own use only and must not be shared.
- You download `NeoEE_Setup.exe` yourself from the NeoEE team's site; EE4Mac only links there.
- EE4Mac does not circumvent any copy protection. Ownership is shown with the GOG installer.
- The files under `src/` replace individual game functions with our own implementations so the game runs on the Mac (performance,
  fixes, Mac integration). They only work together with the original.

**Contact:** Simon Gutjahr · [kontakt@simongutjahr.de](mailto:kontakt@simongutjahr.de)
Rights holders with concerns can reach me by email or through an issue in this repo. I respond promptly.
