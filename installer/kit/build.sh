#!/bin/zsh
# installer/kit/build.sh - baut "EE4Mac.app" auf diesem Mac aus den eigenen Spieldateien des Nutzers ("bring your own game").
#
#   build.sh --gog <GOG-Installer.exe|GOG-Ordner> --neoee <NeoEE_Setup.exe> --lang de|en [--german-patch <EmpireEarth_GerPatchV2.exe>]
#            [--game <Spielordner>] <Ziel.app>
#       Bereitet zuerst per tools/prepare_game.sh (mitgeliefertes bin/innoextract) die Spielordner EmpireEarth/ und
#       EmpireEarth-AoC/ in <Spielordner> vor (Standard ~/Library/Application Support/EE4Mac/Spiel), prueft sie gegen
#       hashes.txt + hashes-<sprache>.txt, liftet und baut dann.
#   build.sh [--lang de|en] --game <fertiger Spielordner> <Ziel.app>      (Entwicklung/Test: Ordner schon vorbereitet)
#
# Die C-Laufzeit ist eigener Code (src/ee_crt.c), keine Microsoft-DLL. Das Kit (dieser Ordner) enthaelt nur eigenen bzw. frei lizenzierten
# Code: pcrecomp (Lifter), unsere Werkzeuge und Overrides, fertige Laufzeit-Objekte, Bibliotheken, innoextract (zlib).
# Kein gm.dls: die Musik nimmt die GS-Instrumente von macOS (Launcher-Einstellung: eigene gm.dls waehlbar).
#
# Ablauf wie die Produktion im Repo: tools/lift_all.sh mit EE_LIFT_PREP=1 (rebase_pe, mark_code),
# tools/lift_gen.sh $GEN x87 (pcrecomp LIFTER-V3) fuer Grundspiel und AoC, dann das Makefile des Repos
# (make GEN=$GEN, make GEN=$GEN aoc; GEN steht in <kit>/GEN) mit den Laufzeit-Objekten aus dem Kit, dann die App
# (Launcher EE4Mac als Hauptprogramm, ee/eeaoc daneben), ad-hoc signiert.
# Braucht die Xcode Command Line Tools (cc, make, python3). Fortschritt fuer die Setup-App auf stdout:
# "@@STEP i/n Text", "@@PCT n" (0-100, gesamt), "@@ERROR Text", "@@DONE Pfad".
# Umgebung: EE_WORK (Arbeitsordner, Standard ~/Library/Caches/EE4Mac/build), EE_JOBS (parallele
# Compiler), EE_KEEP=1 (Arbeitsordner behalten).
set -e
KIT=${0:A:h}
GOG= NEOEE= LANGC= GER= GAME=
while (( $# )); do
    case $1 in
        --gog) GOG=$2; shift 2 ;;
        --neoee) NEOEE=$2; shift 2 ;;
        --lang) LANGC=$2; shift 2 ;;
        --german-patch) GER=$2; shift 2 ;;
        --game) GAME=$2; shift 2 ;;
        --*) echo "@@ERROR Unbekannte Option $1"; exit 1 ;;
        *) break ;;
    esac
done
DEST=${1:?Ziel-App fehlt}
[[ -n $GAME ]] || GAME="$HOME/Library/Application Support/EE4Mac/Spiel"
mkdir -p "$GAME"; GAME=${GAME:A}
WORK=${EE_WORK:-$HOME/Library/Caches/EE4Mac/build}
MEM_GB=$(( $(sysctl -n hw.memsize) / 1073741824 ))
CORES=$(sysctl -n hw.perflevel0.physicalcpu 2>/dev/null || sysctl -n hw.ncpu)
# Parallelität nach Kernen und RAM (je Compiler bis ~3 GB bei den größten Lift-Dateien)
JOBS_MEM=$(( (MEM_GB - 2) / 3 )); (( JOBS_MEM < 1 )) && JOBS_MEM=1
JOBS=${EE_JOBS:-$(( CORES < JOBS_MEM ? CORES : JOBS_MEM ))}
PY=/usr/bin/python3
GEN=$(<"$KIT/GEN")
STEPS=8
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
export MACOSX_DEPLOYMENT_TARGET=14.0

fail() { echo "@@ERROR $*"; exit 1; }
step() { echo "@@STEP $1/$STEPS $2"; }
pct() { echo "@@PCT $1"; }

# --- 1. Voraussetzungen, Spieldateien vorbereiten und pruefen --------------------------
step 1 "Spieldateien vorbereiten"
[[ $(uname -m) = arm64 ]] || fail "Nur Apple Silicon wird unterstützt / Apple Silicon only"
xcrun --find clang >/dev/null 2>&1 || fail "Xcode Command Line Tools fehlen (xcode-select --install)"
"$PY" -c 'import sys' 2>/dev/null || fail "python3 der Command Line Tools fehlt"
xcrun --find make >/dev/null 2>&1 || fail "make der Command Line Tools fehlt"
mkdir -p "$WORK"
free_kb=$(df -k "$WORK" | awk 'NR==2{print $4}')
need_gb=6; [[ -n $NEOEE ]] && need_gb=10
(( ${free_kb:-0} > need_gb * 1000000 )) || fail "Zu wenig freier Speicher: mindestens $need_gb GB nötig / not enough free disk space ($need_gb GB)"
if [[ -n $NEOEE ]]; then
    [[ -n $GOG ]] || fail "GOG-Installer oder -Ordner fehlt (Besitznachweis) / GOG installer or folder missing"
    [[ $LANGC = de || $LANGC = en ]] || fail "Sprache fehlt (de oder en) / language missing (de or en)"
    prep=(--neoee "$NEOEE" --gog "$GOG" --lang "$LANGC" --work "$WORK/prep" --out "$GAME")
    [[ -n $GER ]] && prep+=(--german-patch "$GER")
    echo "Spiel vorbereiten: GOG $GOG, NeoEE $NEOEE, Sprache $LANGC${GER:+, German Patch} → $GAME"
    INNOEXTRACT=$KIT/bin/innoextract /bin/bash "$KIT/tools/prepare_game.sh" "${prep[@]}" 2>&1 | sed -u 's/^FEHLER: */@@ERROR /'
    rc=${pipestatus[1]}
    rm -rf "$WORK/prep"
    (( rc == 0 )) || exit 1        # die @@ERROR-Zeile kam von prepare_game.sh
fi
[[ -d $GAME/EmpireEarth && -d $GAME/EmpireEarth-AoC ]] \
    || fail "Im Spielordner fehlen EmpireEarth und EmpireEarth-AoC: $GAME"
# Sprache aus dem Ergebnis erkennen, falls nicht angegeben (Language.dll gegen die Listen)
if [[ -z $LANGC ]]; then
    for l in de en; do
        ok=1; while read -r sum file; do
            case "$sum" in ''|\#*) continue ;; esac
            [[ -f $GAME/$file && $(shasum -a 256 "$GAME/$file" | awk '{print $1}') = $sum ]] || ok=0
        done < "$KIT/hashes-$l.txt"
        (( ok )) && { LANGC=$l; break }
    done
    [[ -n $LANGC ]] || fail "Language.dll passt zu keiner unterstützten Sprache (de, en) / Language.dll matches no supported language"
fi
for list in "$KIT/hashes.txt" "$KIT/hashes-$LANGC.txt"; do
    while read -r sum file; do
        case "$sum" in ''|\#*) continue ;; esac
        [[ -f $GAME/$file ]] || fail "$file fehlt im Spielordner / missing in game folder"
        have=$(shasum -a 256 "$GAME/$file" | awk '{print $1}')
        [[ $have = $sum ]] || fail "$file passt nicht (sha256 $have). Falsche NeoEE-Version oder Sprache? Erwartet: NeoEE 2.0.0.5 / does not match: wrong NeoEE version?"
    done < "$list"
done
[[ -d $GAME/EmpireEarth/Data && -d $GAME/EmpireEarth-AoC/Data ]] || fail "Ordner Data fehlt im Spielordner"
echo "Spielordner $GAME ($LANGC), $MEM_GB GB RAM, $CORES Kerne, $JOBS Compiler parallel, Kit $(cat "$KIT/VERSION" 2>/dev/null)"
pct 4

# --- 2. Arbeitsordner: Kit verlinken, Laufzeit-Objekte, alte Lifts weg ----------------
step 2 "Arbeitsordner vorbereiten"
cd "$WORK"
rm -rf build .venv
for d in src tools analysis vendor app Makefile; do ln -sfn "$KIT/$d" "$d"; done
# Python der Command Line Tools mit capstone/pefile aus dem Kit (lift_all.sh und Makefile rufen .venv/bin/python)
mkdir -p .venv/bin
cat > .venv/bin/python <<SH
#!/bin/sh
PYTHONPATH="$KIT/py" PYTHONDONTWRITEBYTECODE=1 exec $PY -s "\$@"
SH
chmod +x .venv/bin/python
# fertige Laufzeit-Objekte dorthin, wo das Makefile sie erwartet (kopiert: neuer als die Quellen im Kit)
mkdir -p build/obj$GEN build/aoc/obj$GEN
cp -R "$KIT/rt/ee" build/obj$GEN/rt
cp -R "$KIT/rt/aoc" build/aoc/obj$GEN/rt
cp -R "$KIT/rt/dmusic" build/obj$GEN/dmusic
cp -R "$KIT/rt/dmusic" build/aoc/obj$GEN/dmusic
pct 5

# Lift mit grobem Fortschritt über die Zeit; $1 von, $2 bis, $3 erwartete Sekunden, Rest: Aufruf
lift_run() {
    local from=$1 to=$2 secs=$3; shift 3
    local log=$WORK/build/lift_$from.out
    "$@" > "$log" 2>&1 &
    local p=$! t=0
    while kill -0 $p 2>/dev/null; do
        sleep 5; t=$((t + 5))
        local v=$((from + t * (to - from) / secs)); (( v > to - 1 )) && v=$((to - 1))
        pct $v
    done
    wait $p || { cat "$log"; return 1; }
    cat "$log"
    ! grep -q '^FAIL' "$log"
}
export EE_ROOT=$WORK
mkdir -p build/aoc

# --- 3. Grundspiel liften (die exe dauert am längsten, die DLLs laufen nebenher) -------
step 3 "Grundspiel übersetzen (Lift, ca. 4–10 min)"
EE_LIFT_PREP=1 EE_GAME=$GAME/EmpireEarth tools/lift_all.sh > build/prep.log 2>&1 || { cat build/prep.log; fail "Umbasieren fehlgeschlagen (build/prep.log)"; }
if (( MEM_GB < 16 )); then   # wenig RAM: erst die exe allein, dann die DLLs
    lift_run 3 17 450 env EE_GAME=$GAME/EmpireEarth tools/lift_gen.sh $GEN x87 ee || fail "Lift fehlgeschlagen (build/lift${GEN}_*.log)"
    lift_run 17 22 120 env EE_GAME=$GAME/EmpireEarth tools/lift_gen.sh $GEN x87 sxlrt233 lle dx7hrdisplay dx7hrtnl dx7hrgame \
        default tcpprotocol language neoee drexmod mss32 mssmixer mp3dec binkw32 \
        || fail "Lift fehlgeschlagen (build/lift${GEN}_*.log)"
else
    lift_run 3 22 330 env EE_GAME=$GAME/EmpireEarth tools/lift_gen.sh $GEN x87 || fail "Lift fehlgeschlagen (build/lift${GEN}_*.log)"
fi
pct 22

# --- 4. AoC liften (gemeinsame DLLs sind Links auf die des Grundspiels) ---------------
step 4 "Zeitalter der Eroberungen übersetzen (Lift, ca. 2–6 min)"
EE_LIFT_PREP=1 EE_AOC=1 EE_GAME=$GAME/EmpireEarth-AoC tools/lift_all.sh > build/aoc/prep.log 2>&1 \
    || { cat build/aoc/prep.log; fail "Umbasieren fehlgeschlagen (build/aoc/prep.log)"; }
lift_run 22 32 260 env EE_AOC=1 EE_GAME=$GAME/EmpireEarth-AoC tools/lift_gen.sh $GEN x87 || fail "Lift fehlgeschlagen (build/aoc/lift${GEN}_*.log)"
for d in build/*_gen$GEN build/aoc/*_gen$GEN; do
    [[ -f $d/recomp_dispatch.c ]] || fail "Lift unvollständig: $d (build/lift${GEN}_*.log)"
done
pct 32

# --- 5./6. Kompilieren: das Makefile des Repos, Laufzeit und Bibliotheken aus dem Kit -
MK=(GEN=$GEN PY=$WORK/.venv/bin/python "RT_SRC=$(cat "$KIT/rt/rt_src.txt")" "DM_SRC=$(cat "$KIT/rt/dm_src.txt")"
    "SDL=" "SDL_LIBS=$(cat "$KIT/link.txt")")
compile() {   # $1 von, $2 bis, $3 Zahl der Dateien, $4 Binary, Rest: make-Ziel/Variablen
    local from=$1 to=$2 total=$3 exe=$4; shift 4
    local n=0
    make -j"$JOBS" "${MK[@]}" "$@" 2>>build/make.err | while IFS= read -r line; do
        print -r -- "$line" >> build/make.out
        case "$line" in
            "cc -c"*) n=$((n + 1)); echo "@@PCT $((from + n * (to - from) / total))" ;;
        esac
    done
    [[ -x $exe ]] || { tail -20 build/make.err; fail "Kompilieren fehlgeschlagen (build/make.err)"; }
}
count() { local n; n=$(print -l ${^@}/recomp_[0-9]*.c(N) | wc -l); echo $((n + 3)); }

step 5 "Grundspiel kompilieren (ca. 5–20 min, $JOBS parallel)"
compile 32 62 $(count build/*_gen$GEN) build/ee || exit 1
pct 62

step 6 "Zeitalter der Eroberungen kompilieren (ca. 3–15 min)"
# die mit dem Grundspiel geteilten Lifts sind schon kompiliert (gleiche Flags): Objekte mitbenutzen
own=()
for d in build/aoc/*_gen$GEN; do
    n=${${d:t}%_gen$GEN}
    if [[ -L $d ]]; then ln -sfn ../../obj$GEN/$n build/aoc/obj$GEN/$n; else own+=($d); fi
done
compile 62 92 $(count $own) build/eeaoc aoc || exit 1
pct 92

# --- 7. App zusammensetzen (Launcher EE4Mac als Hauptprogramm, ee/eeaoc daneben, Spielordner nur verwiesen) -----
step 7 "App zusammensetzen"
tmp="$DEST.tmp"
rm -rf "$tmp"
mkdir -p "${DEST:h}"
cp -R "$KIT/app" "$tmp"
c="$tmp/Contents"; r="$c/Resources"
cp build/ee build/eeaoc "$c/MacOS/"
mkdir -p "$r/ee" "$r/aoc"
cp -RL build/dlls "$r/ee/dlls"                 # build/aoc/dlls verlinkt DLLs des Grundspiels
cp -RL build/aoc/dlls "$r/aoc/dlls"
print -r -- "$GAME" > "$r/game-path"
print -r -- "$LANGC" > "$r/game-lang"
# App-Symbol (icon.icns) bringt die Vorlage mit (art/EE4Mac.icns)
pct 96

# --- 8. Signieren, installieren -------------------------------------------------------
step 8 "Signieren und installieren"
for f in "$c/Frameworks"/*.dylib "$c/MacOS/ee" "$c/MacOS/eeaoc" "$c/MacOS/EE4Mac"; do codesign --force -s - "$f" >/dev/null 2>&1 || fail "Signieren fehlgeschlagen ($f)"; done
codesign --force -s - "$tmp" >/dev/null 2>&1 || fail "Signieren fehlgeschlagen"
codesign -v --strict "$tmp" >/dev/null 2>&1 || fail "Signatur ungültig"
xattr -dr com.apple.quarantine "$tmp" 2>/dev/null || true
rm -rf "$DEST"
mv "$tmp" "$DEST"
if [[ -z $EE_KEEP ]]; then cd /; rm -rf "$WORK"; fi
pct 100
echo "@@DONE $DEST"
