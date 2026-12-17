#!/bin/zsh
# tools/build_launcher.sh - baut den SwiftUI-Launcher (launcher/*.swift) nach build/launcher, ohne Xcode-Projekt.
#   tools/build_launcher.sh            # nur bauen
#   tools/build_launcher.sh --snap     # dazu jede Seite als PNG nach build/launcher-snap/ (ohne Fenster auf dem Bildschirm, ohne Spielstart)
#   tools/build_launcher.sh --dry      # Trockenlauf-Matrix: Start-Umgebung für 3 simulierte Bildschirme, beide Spiele
# Der Launcher ist Contents/MacOS/EE4Mac der App (Kit: tools/make_kit.sh baut ihn aus HEAD); Entwickler: tools/make_apps.sh.
set -e
ROOT=${0:A:h:h}
cd "$ROOT"
mkdir -p build
if [[ ! -x build/launcher || -n "$(find launcher -name '*.swift' -newer build/launcher)" ]]; then
    swiftc -O -parse-as-library -swift-version 5 -target arm64-apple-macos14.0 launcher/*.swift -o build/launcher
fi
echo build/launcher
case $1 in
--snap)
    mkdir -p build/launcher-snap
    for lang in de en; do for page in play settings mp about; do
        out=build/launcher-snap/$lang-$page.png
        EE_LAUNCHER_PAGE=$page EE_LAUNCHER_SNAPSHOT=$ROOT/$out EE_LAUNCHER_SIZE=900x860 EE_LAUNCHER_SCREEN=${EE_LAUNCHER_SCREEN:-1728x1117@2:120} \
            build/launcher -AppleLanguages "($lang)" 2>&1 | tail -1
    done; done ;;
--dry)
    for scr in "1280x832@2:120" "1800x1169@2:60" "1920x1080@1:60"; do
        for g in ee aoc; do echo "=== $g $scr"; build/launcher --dry-run $g --screen $scr; done
    done ;;
esac
