#!/bin/sh
# tools/bundle_libs.sh <App.app> <Binary im Bundle>... - die Homebrew-Bibliotheken (SDL2/SDL3,
# SDL2_ttf, ffmpeg und was sie brauchen) nach Contents/Frameworks kopieren und alle Verweise
# per install_name_tool auf @executable_path/../Frameworks umschreiben, damit die App auf einem
# Mac ohne Homebrew läuft. Aus em4-recomp (tools/bundle_libs.sh), hier für mehrere Binaries.
# Signiert wird danach (tools/make_portable.sh): jede Änderung macht die Signatur ungültig.
# DEPS=<prefix> (tools/build_deps.sh): die eigenen Builds statt Homebrew (Installer, tools/make_kit.sh).
set -e
app=$1; shift
[ -d "$app/Contents/MacOS" ] || { echo "kein App-Bundle: $app"; exit 1; }
fw="$app/Contents/Frameworks"
mkdir -p "$fw"
if [ -n "$DEPS" ]; then
    LIBDIR=$(cd "$DEPS/lib" && pwd -P) || { echo "DEPS/lib nicht gefunden: $DEPS"; exit 1; }
    PFX=$(cd "$DEPS" && pwd -P)
else
    LIBDIR=/opt/homebrew/lib; PFX=/opt/homebrew
fi
# otool -L ohne Kopfzeile, nur der Pfad (Pfade im Bundle enthalten Leerzeichen: alles zeilenweise)
otool_paths() { otool -L "$1" | tail -n +2 | sed -E 's/^[[:space:]]+//; s/ \(compatibility version .*$//'; }
is_ext() { case "$1" in "$PFX"/*|/opt/homebrew/*|@rpath/*|@loader_path/*) return 0 ;; esac; return 1; }
deps() {   # Abhängigkeiten als absolute Quellpfade; @rpath/@loader_path über $LIBDIR
    otool_paths "$1" | while IFS= read -r d; do
        case "$d" in
            @rpath/*|@loader_path/*) b=$(basename "$d"); if [ -f "$LIBDIR/$b" ]; then printf '%s\n' "$LIBDIR/$b"; fi ;;
            *) if is_ext "$d"; then printf '%s\n' "$d"; fi ;;
        esac
    done
}
refs() { otool_paths "$1" | while IFS= read -r d; do if is_ext "$d"; then printf '%s\n' "$d"; fi; done; }
# sdl2-compat lädt SDL3 erst zur Laufzeit, als @loader_path/libSDL3.dylib
cp -L "$LIBDIR/libSDL3.0.dylib" "$fw/libSDL3.dylib"; chmod u+w "$fw/libSDL3.dylib"
queue=$(mktemp); seen=" libSDL3.dylib libSDL3.0.dylib "
for b in "$@"; do printf '%s\n' "$b" >> "$queue"; done
printf '%s\n' "$fw/libSDL3.dylib" >> "$queue"
while [ -s "$queue" ]; do
    f=$(head -n 1 "$queue"); tail -n +2 "$queue" > "$queue.n"; mv "$queue.n" "$queue"
    deps "$f" > "$queue.d"
    while IFS= read -r d; do
        base=$(basename "$d")
        case "$seen" in *" $base "*) continue ;; esac
        seen="$seen$base "
        cp -L "$d" "$fw/$base"; chmod u+w "$fw/$base"
        printf '%s\n' "$fw/$base" >> "$queue"
    done < "$queue.d"
done
rm -f "$queue" "$queue.d"
fix() {   # $1 = Datei: jeden Homebrew-/rpath-Verweis auf die Kopie im Bundle umbiegen
    refs "$1" > "$fw/.refs"
    while IFS= read -r d; do
        b=$(basename "$d"); [ "$b" = libSDL3.0.dylib ] && b=libSDL3.dylib
        [ -f "$fw/$b" ] && install_name_tool -change "$d" "@executable_path/../Frameworks/$b" "$1" 2>/dev/null
    done < "$fw/.refs"
    rm -f "$fw/.refs"
}
for lib in "$fw"/*.dylib; do
    install_name_tool -id "@executable_path/../Frameworks/$(basename "$lib")" "$lib" 2>/dev/null
    fix "$lib"
done
for b in "$@"; do fix "$b"; done
left=$( (for b in "$@"; do otool -L "$b"; done; for l in "$fw"/*.dylib; do otool -L "$l" | tail -n +2; done) | grep -F -e /opt/homebrew/ -e "$PFX/" -e @rpath/ -e @loader_path/ | grep -c . || true)
echo "$(ls "$fw" | wc -l | tr -d ' ') Bibliotheken eingebettet, offene Homebrew-Verweise: $left"
[ "$left" = 0 ]
