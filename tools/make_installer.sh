#!/bin/sh
# tools/make_installer.sh [--skip-kit] [--kit <ordner>] (aus em4-recomp übernommen)
# Baut den Installer build/release/EE4Mac-Installer.pkg und das Kit build/release/EE4Mac-Kit-<ver>.zip (Version aus VERSION, EE4MAC_VERSION=X.Y.Z überschreibt):
#   1. Build-Kit (tools/make_kit.sh, Standard build/kit; --skip-kit nimmt das vorhandene)
#   2. Setup-App (SwiftUI) → build/installer/EE4Mac Setup.app, Kit in Contents/Resources/kit
#   3. pkgbuild + productbuild (Willkommen, Hinweise, Lizenzen auf Deutsch und Englisch, postinstall)
# Das .pkg wird hier NICHT installiert. Enthält kein Spiel, keinen Spielcode, keine NeoEE-Dateien.
set -e
export COPYFILE_DISABLE=1
cd "$(dirname "$0")/.."
KIT=build/kit
SKIP=0
while [ $# -gt 0 ]; do
    case "$1" in
        --skip-kit) SKIP=1 ;;
        --kit) KIT=${2:?--kit braucht einen Ordner}; SKIP=1; shift ;;
        *) echo "Unbekannte Option: $1"; exit 1 ;;
    esac
    shift
done

if [ "$SKIP" = 0 ]; then tools/make_kit.sh "$KIT"; fi
[ -f "$KIT/build.sh" ] || { echo "Kit fehlt ($KIT/build.sh) – tools/make_kit.sh ausführen oder --kit angeben"; exit 1; }

REV=$(git rev-parse --short HEAD 2>/dev/null || echo dev)
VER=${EE4MAC_VERSION:-$(tr -d " \n" < VERSION)}
OUT=build/installer
APP="$OUT/EE4Mac Setup.app"
REL=build/release
PKG="$REL/EE4Mac-Installer.pkg"
rm -rf "$OUT"; mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources" "$REL"

echo "== Setup-App bauen"
swiftc -O -parse-as-library -swift-version 5 -target arm64-apple-macos14.0 \
    installer/setup/*.swift -o "$APP/Contents/MacOS/EE4MacSetup"
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
 <key>CFBundleIdentifier</key><string>de.simongutjahr.ee4mac.setup</string>
 <key>CFBundleName</key><string>EE4Mac Setup</string>
 <key>CFBundleDisplayName</key><string>EE4Mac Setup</string>
 <key>CFBundleExecutable</key><string>EE4MacSetup</string>
 <key>CFBundleIconFile</key><string>icon</string>
 <key>CFBundlePackageType</key><string>APPL</string>
 <key>CFBundleShortVersionString</key><string>$VER</string>
 <key>CFBundleVersion</key><string>$VER.$REV</string>
 <key>LSMinimumSystemVersion</key><string>14.0</string>
 <key>LSArchitecturePriority</key><array><string>arm64</string></array>
 <key>NSHighResolutionCapable</key><true/>
 <key>NSLocalNetworkUsageDescription</key><string>EE4Mac Setup</string>
 <key>NSPrincipalClass</key><string>NSApplication</string>
 <key>CFBundleDevelopmentRegion</key><string>de</string>
</dict></plist>
PLIST
echo "== Kit kopieren ($KIT)"
ditto --noextattr --noqtn "$KIT" "$APP/Contents/Resources/kit"
chmod +x "$APP/Contents/Resources/kit/build.sh"
# eigenes Symbol (art/EE4Mac.icns, erzeugt von art/make_art.sh; keine Spielgrafik)
cp art/EE4Mac.icns "$APP/Contents/Resources/icon.icns"
codesign --force --deep -s - "$APP"

echo "== Paket bauen"
STAGE=$OUT/pkgroot; SCRIPTS=$OUT/scripts
mkdir -p "$STAGE" "$SCRIPTS" "$OUT/res"
ditto --noextattr --noqtn "$APP" "$STAGE/EE4Mac Setup.app"
xattr -cr "$STAGE" 2>/dev/null || true      # sonst landen AppleDouble-Dateien (._*) im Payload
cp installer/pkg/postinstall "$SCRIPTS/postinstall"; chmod +x "$SCRIPTS/postinstall"
cp installer/pkg/welcome.html installer/pkg/readme.html installer/pkg/license.html "$OUT/res/"
# Nicht relocatable: immer nach /Applications
pkgbuild --analyze --root "$STAGE" "$OUT/components.plist" >/dev/null
plutil -replace 0.BundleIsRelocatable -bool NO "$OUT/components.plist"
pkgbuild --root "$STAGE" --component-plist "$OUT/components.plist" \
    --identifier de.simongutjahr.ee4mac.setup.pkg --version "$VER" \
    --install-location /Applications --scripts "$SCRIPTS" "$OUT/setup-component.pkg"
cat > "$OUT/distribution.xml" <<XML
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>EE4Mac – Empire Earth für den Mac (Empire Earth + Art of Conquest)</title>
    <welcome file="welcome.html" mime-type="text/html"/>
    <license file="license.html" mime-type="text/html"/>
    <readme file="readme.html" mime-type="text/html"/>
    <options customize="never" require-scripts="false" hostArchitectures="arm64"/>
    <allowed-os-versions><os-version min="14.0"/></allowed-os-versions>
    <domains enable_anywhere="false" enable_currentUserHome="false" enable_localSystem="true"/>
    <choices-outline><line choice="default"><line choice="de.simongutjahr.ee4mac.setup.pkg"/></line></choices-outline>
    <choice id="default"/>
    <choice id="de.simongutjahr.ee4mac.setup.pkg" visible="false" title="EE4Mac Setup">
        <pkg-ref id="de.simongutjahr.ee4mac.setup.pkg"/>
    </choice>
    <pkg-ref id="de.simongutjahr.ee4mac.setup.pkg" version="$VER" onConclusion="none">setup-component.pkg</pkg-ref>
</installer-gui-script>
XML
rm -f "$PKG"
productbuild --distribution "$OUT/distribution.xml" --resources "$OUT/res" --package-path "$OUT" "$PKG"

# Kit als Zip (Updater/CI: EE4Mac-Kit-<ver>.zip), ohne Spieldaten
rm -f "$REL/EE4Mac-Kit-$VER.zip"
ditto -c -k --norsrc --noextattr --keepParent "$KIT" "$REL/EE4Mac-Kit-$VER.zip"

echo "== Ergebnis"
ls -lh "$PKG" | awk '{print $5, $9}'
pkgutil --payload-files "$PKG" | head -25
echo "   … $(pkgutil --payload-files "$PKG" | wc -l | tr -d ' ') Einträge im Payload"
# Gegenprobe: im Paket darf nichts aus dem Spiel stecken
if pkgutil --payload-files "$PKG" | grep -Ei '\.(dll|exe|ssa|bik|asi|dls)$|recomp_[0-9]+\.c$|recomp_funcs'; then echo "FEHLER: Spieldaten im Paket"; exit 1; fi
echo "   Gegenprobe ok: kein .dll/.exe/.ssa/.bik/.dls/Lift im Paket"
ls -lh "$REL/EE4Mac-Kit-$VER.zip" | awk '{print $5, $9}'
