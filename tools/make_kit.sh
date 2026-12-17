#!/bin/zsh
# tools/make_kit.sh [kit-ordner] - das Build-Kit für den Installer (installer/kit/build.sh)
# zusammenstellen, Standard build/kit. Aus em4-recomp (tools/make_kit.sh) übernommen. Enthält nur
# eigenen bzw. frei lizenzierten Code: pcrecomp (Lifter, MIT), unsere Werkzeuge, Overrides und Seeds, innoextract (zlib,
# tools/build_innoextract.sh) und prepare_game.sh ("bring your own game"), der SwiftUI-Launcher (launcher/, aus HEAD gebaut),
# das Makefile des Repos, fertige Laufzeit-Objekte (win32hle + src/ + dmusic, je Grundspiel und AoC,
# gegen DEPS gebaut, macOS 14), eine App-Vorlage mit den Bibliotheken aus DEPS (SDL, LGPL-ffmpeg,
# FreeType), capstone + pefile. Nichts aus dem Spiel: kein Lift, kein Binary, keine Spieldateien.
#
# Die Lifts und Compiler-Flags kommen beim Nutzer aus dem Makefile und tools/lift_all.sh +
# tools/lift_gen.sh, wie die Produktion hier: LIFTER-V3-Lift (lift_gen.sh 4 x87), make GEN=4.
# Gebaut wird aus den **Commits** (HEAD von ee-recomp, vendor/pcrecomp und vendor/dmusic, per
# git archive nach build/kitsrc), nicht aus dem Arbeitsbaum: halbfertige Änderungen anderer bleiben
# draußen. Nach neuen Commits an Makefile, src/, win32hle, Lifter oder dmusic: make installer.
#
# DEPS=<prefix> (tools/build_deps.sh); ohne: build/deps/prefix, sonst der von em4-recomp
# (../em4-recomp/build/deps/prefix), sonst wird tools/build_deps.sh aufgerufen.
set -e
ROOT=${0:A:h:h}
cd "$ROOT"
KIT=${1:-build/kit}
if [[ -z $DEPS ]]; then
    for d in build/deps/prefix ../em4-recomp/build/deps/prefix; do [[ -d $d/lib ]] && { DEPS=$d; break; }; done
    [[ -n $DEPS ]] || { tools/build_deps.sh; DEPS=build/deps/prefix; }
fi
DEPS=${DEPS:A}
export MACOSX_DEPLOYMENT_TARGET=14.0
PKGCONF=(env PKG_CONFIG_PATH= PKG_CONFIG_LIBDIR=$DEPS/lib/pkgconfig pkg-config)
LIBS=(sdl2 SDL2_ttf libavformat libavcodec libswscale libswresample libavutil)
SDLF="$($PKGCONF --cflags $LIBS) -DHLE_WITH_FFMPEG"
J=$(sysctl -n hw.ncpu)
GEN=4                                         # wie die Produktion (Makefile: GEN=4 = LIFTER-V3, V3_L4)
ver="$(git rev-parse --short HEAD) pcrecomp $(git -C vendor/pcrecomp rev-parse --short HEAD) dmusic $(git -C vendor/dmusic rev-parse --short HEAD)"
git diff --quiet HEAD -- Makefile src tools installer analysis || echo "Hinweis: ungespeicherte Änderungen im Repo bleiben draußen (Kit = HEAD)"
git -C vendor/pcrecomp diff --quiet HEAD || echo "Hinweis: ungespeicherte Änderungen in vendor/pcrecomp bleiben draußen (Kit = HEAD)"
SRCD=$ROOT/build/kitsrc
rm -rf $SRCD; mkdir -p $SRCD/vendor/pcrecomp $SRCD/vendor/dmusic
git archive HEAD | tar -x -C $SRCD
git -C vendor/pcrecomp archive HEAD | tar -x -C $SRCD/vendor/pcrecomp
git -C vendor/dmusic archive HEAD | tar -x -C $SRCD/vendor/dmusic
ln -s $ROOT/.venv $SRCD/.venv
[[ $KIT = /* ]] || KIT=$ROOT/$KIT
cd $SRCD
KO=build/kitobj

echo "== Laufzeit-Objekte (DEPS $DEPS)"
rm -rf $KO
make -j$J kit-rt GEN=$GEN OBJ=$KO/ee SDL="$SDLF"
make -j$J kit-rt GEN=$GEN OBJ=$KO/aoc B=build/aoc GAMEDEF=-DEE_AOC FIXES=src/fix/aoc.c SDL="$SDLF"

rm -rf "$KIT"
mkdir -p "$KIT"/{tools,src/fix,analysis,rt,py,app} "$KIT"/vendor/pcrecomp/runtime/recomp32
cp installer/kit/build.sh installer/kit/hashes.txt installer/kit/hashes-*.txt "$KIT"/
mkdir -p "$KIT"/bin "$KIT"/licenses/innoextract
[[ -x $ROOT/build/innoextract/innoextract ]] || "$ROOT"/tools/build_innoextract.sh >/dev/null
cp $ROOT/build/innoextract/innoextract "$KIT"/bin/
cp $ROOT/build/innoextract/LICENSE "$KIT"/licenses/innoextract/LICENSE
cp tools/prepare_game.sh "$KIT"/tools/
cp Makefile "$KIT"/
cp tools/lift_all.sh tools/lift_gen.sh tools/mark_code.py tools/rebase_pe.py tools/apply_overrides.py tools/merge_dispatch.py \
   tools/missing_targets.py tools/ico2png.py "$KIT"/tools/
cp src/fix/ee.c src/fix/aoc.c "$KIT"/src/fix/
cp src/dm_reverb.h "$KIT"/src/                   # Makefile: Abhängigkeit von dmusic.o
cp -R analysis/seeds "$KIT"/analysis/
# pcrecomp: Lifter (Python) + Header der Laufzeit
cp -R vendor/pcrecomp/tools vendor/pcrecomp/templates "$KIT"/vendor/pcrecomp/
cp vendor/pcrecomp/LICENSE vendor/pcrecomp/NOTICE "$KIT"/vendor/pcrecomp/
cp -R vendor/pcrecomp/LICENSES "$KIT"/vendor/pcrecomp/
cp vendor/pcrecomp/runtime/recomp32/*.h "$KIT"/vendor/pcrecomp/runtime/recomp32/
# Python-Pakete für das System-python3 (capstone lädt libcapstone.dylib per ctypes)
SP=(.venv/lib/python3*/site-packages)
cp -R $SP[1]/capstone $SP[1]/pefile.py $SP[1]/peutils.py $SP[1]/ordlookup "$KIT"/py/
# Laufzeit-Objekte und die Namen, unter denen das Makefile sie erwartet (RT_SRC, DM_SRC)
cp -R $KO/ee/rt "$KIT"/rt/ee
cp -R $KO/aoc/rt "$KIT"/rt/aoc
cp -R $KO/ee/dmusic "$KIT"/rt/dmusic
(cd "$KIT"/rt/ee && print -l *.o) | sed 's/\.o$/.c/' | tr '\n' ' ' > "$KIT"/rt/rt_src.txt
(cd "$KIT"/rt/dmusic && find . -name '*.o' | sort) | sed 's|^\./|vendor/dmusic/|; s/\.o$/.c/' | tr '\n' ' ' > "$KIT"/rt/dm_src.txt
find "$KIT" -name __pycache__ -prune -exec rm -rf {} +
find "$KIT" -name '.DS_Store' -delete

echo "== App-Vorlage"
app="$KIT/app"; c=$app/Contents
mkdir -p $c/MacOS $c/Resources
# Launcher = Hauptprogramm der App (Contents/MacOS/EE4Mac), aus den Quellen von HEAD
swiftc -O -parse-as-library -swift-version 5 -target arm64-apple-macos14.0 launcher/*.swift -o $c/MacOS/EE4Mac
VER=${EE4MAC_VERSION:-$(tr -d " \n" < $ROOT/VERSION)}
cat > $c/Info.plist <<PL
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleName</key><string>EE4Mac</string>
  <key>CFBundleDisplayName</key><string>EE4Mac</string>
  <key>CFBundleIdentifier</key><string>de.simongutjahr.ee4mac</string>
  <key>CFBundleExecutable</key><string>EE4Mac</string>
  <key>CFBundleIconFile</key><string>icon</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$VER</string>
  <key>CFBundleVersion</key><string>$VER.${ver%% *}</string>
  <key>LSMinimumSystemVersion</key><string>14.0</string>
  <key>LSArchitecturePriority</key><array><string>arm64</string></array>
  <key>NSHighResolutionCapable</key><true/>
  <key>LSApplicationCategoryType</key><string>public.app-category.strategy-games</string>
  <key>NSLocalNetworkUsageDescription</key><string>Für Mehrspieler-Partien im lokalen Netz (LAN). / For LAN multiplayer.</string>
</dict></plist>
PL
# Bibliotheken: ein Referenz-Binary mit denselben Bibliotheken wie das Spiel, tools/bundle_libs.sh
# kopiert sie (rekursiv, SDL3 für sdl2-compat) und biegt die Verweise auf @executable_path um
ref=$KO/ref; mkdir -p $ref
print 'int main(void){return 0;}' > $ref/ref.c
cc -c $ref/ref.c -o $ref/ref.o
cc $ref/ref.o $($PKGCONF --libs $LIBS) -framework OpenGL -lpthread -lm -o $c/MacOS/ref
DEPS=$DEPS tools/bundle_libs.sh "$app" $c/MacOS/ref
# Link-Liste: Bibliotheken → Kopie in der Vorlage (Pfad relativ zum Arbeitsordner), System-Frameworks
otool -L $c/MacOS/ref | tail -n +2 | awk '{print $1}' | while read -r d; do
    case $d in
        /System/Library/Frameworks/*) f=${d#/System/Library/Frameworks/}; printf ' -framework %s' ${f%%.framework*} ;;
        /usr/lib/*) ;;
        @executable_path/../Frameworks/*) b=${d:t}
           [[ -f $c/Frameworks/$b ]] || { echo "fehlt in der Vorlage: $b" >&2; exit 1; }
           printf ' app/Contents/Frameworks/%s' $b ;;
        *) echo "unerwarteter Verweis: $d" >&2; exit 1 ;;
    esac
done > "$KIT"/link.txt
rm -f $c/MacOS/ref
for f in $c/Frameworks/*.dylib; do codesign --force -s - $f 2>/dev/null; done
# App-Symbol: eigenes Motiv (art/EE4Mac.icns, art/make_art.sh), keine Spielgrafik
cp art/EE4Mac.icns $c/Resources/icon.icns
[[ -d $DEPS/share/licenses ]] && cp -R $DEPS/share/licenses $c/Resources/licenses
mkdir -p $c/Resources/licenses/dmusic && cp vendor/dmusic/LICENSE.md $c/Resources/licenses/dmusic/
print -r -- "EE4Mac $VER, GEN=$GEN, $ver, $(date '+%d.%m.%Y %H:%M')" > "$KIT"/VERSION
print -r -- $GEN > "$KIT"/GEN
chmod +x "$KIT"/build.sh "$KIT"/tools/lift_all.sh "$KIT"/tools/lift_gen.sh

# Gegenprobe: nichts Gelifteltes oder aus dem Spiel im Kit
if find "$KIT" -type f \( -name 'recomp_[0-9]*.c' -o -name 'recomp_funcs.h' -o -iname '*.exe' -o -iname '*.dll' \
        -o -iname '*.ssa' -o -iname '*.asi' -o -iname '*.dls' -o -iname '*.bik' -o -name 'ee' -o -name 'eeaoc' -o -name 'game.ico' \) | grep .; then
    echo "Kit enthält Spieldaten oder Geliftetes – abgebrochen"; exit 1
fi
echo "Kit: $KIT ($(du -sh "$KIT" | cut -f1)), Stand $(cat "$KIT"/VERSION), Link:$(cat "$KIT"/link.txt)"
