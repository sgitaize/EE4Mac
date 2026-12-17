#!/bin/zsh
# tools/make_guide_shots.sh - erzeugt die Bilder der Anleitung (docs/INSTALL.md, docs/INSTALL.en.md) nach docs/img/.
#   Setup: Demo-Modus (EE_SETUP_DEMO) mit festen Beispielwerten und Platzhalter-Home /Users/name, ohne Systemabfragen, ohne Bau.
#   Launcher: Schnappschuss-Modus (EE_LAUNCHER_SNAPSHOT) mit Beispielbildschirm. Kein sichtbares Fenster, kein Ton, kein Spielstart.
#   tools/make_guide_shots.sh [Ausgabeordner]      (Standard docs/img)
set -e
ROOT=${0:A:h:h}
cd "$ROOT"
OUT=${1:-docs/img}; mkdir -p "$OUT"; OUT=${OUT:A}
W=$(mktemp -d "${TMPDIR:-/tmp}/ee4mac-shots.XXXXXX")
trap 'rm -rf "$W"' EXIT
# Setup als kleines Bundle (damit das Symbol erscheint)
APP="$W/EE4Mac Setup.app"; mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
swiftc -O -parse-as-library -swift-version 5 -target arm64-apple-macos14.0 installer/setup/*.swift -o "$APP/Contents/MacOS/EE4MacSetup" 2>&1 | grep -E "error:" || true
cp art/EE4Mac.icns "$APP/Contents/Resources/icon.icns"
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict><key>CFBundleIdentifier</key><string>de.sgitaize.ee4mac.setup</string><key>CFBundleExecutable</key><string>EE4MacSetup</string>
<key>CFBundleIconFile</key><string>icon</string><key>CFBundlePackageType</key><string>APPL</string><key>NSHighResolutionCapable</key><true/></dict></plist>
PLIST
shot() {   # sprache name seite demo
    local lang=$1 name=$2 page=$3 demo=$4
    EE_SETUP_UILANG=$lang EE_SETUP_LANG=$lang EE_SETUP_DEMO=$demo EE_SETUP_PAGE=$page EE_SETUP_KIT=$ROOT/build/kit \
    EE_SETUP_SNAPSHOT=$OUT/setup-$lang-$name.png EE_SETUP_SNAP_DELAY=2 "$APP/Contents/MacOS/EE4MacSetup" 2>&1 | grep -v "^$" | tail -1
}
for lang in de en; do
    shot $lang 1-willkommen 0 1
    shot $lang 2-dateien 1 1
    shot $lang 2b-ohne-patch 1 nopatch
    shot $lang 3-voraussetzungen 2 1
    shot $lang 3b-xcode-fehlt 2 clt
    shot $lang 4-ziel 3 1
    EE_SETUP_LOG=1 shot $lang 5-bauen 4 1
    shot $lang 6-fertig 5 1
done
# Launcher
tools/build_launcher.sh >/dev/null
for lang in de en; do for page in play settings mp about; do
    EE_LAUNCHER_PAGE=$page EE_LAUNCHER_SNAPSHOT=$OUT/launcher-$lang-$page.png EE_LAUNCHER_SIZE=900x860 \
    EE4MAC_FAKE_VERSION=$(tr -d " \n" < VERSION) EE_LAUNCHER_SCREEN=1728x1117@2:120 build/launcher -AppleLanguages "($lang)" 2>&1 | tail -1
done; done
ls "$OUT"
