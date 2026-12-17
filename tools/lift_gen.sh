#!/bin/zsh
# tools/lift_gen.sh <gen> [x87] [name …] - lift the images with pcrecomp's LIFTER-V3 emission
# (from em4-recomp, docs there: LIFTER-V3.md) into build/<name>_gen<gen>: RECOMP_LIFT_V3=1 (direct
# tails, flag liveness, register masks), with "x87" also RECOMP_X87_STATIC=1 (static x87 stack).
# The images and seeds are tools/lift_all.sh's: run that once first (it rebases the DLLs into
# build/dlls). Overrides (src/fix/*.c) are passed as RECOMP_OPAQUE. Logs: build/lift<gen>_<name>.log.
# EE_AOC=1: The Art of Conquest into build/aoc (shared DLLs linked to the base game's lift).
# Then: make GEN=<gen> OBJ=build/obj<gen> EXE=… LIFTDEFS=… (Makefile V3 settings).
set -e
ROOT=${EE_ROOT:-${0:A:h:h}}           # EE_ROOT: Arbeitsordner des Installers (installer/kit/build.sh)
G=${1:?usage: tools/lift_gen.sh <gen> [x87] [name …]}; shift
X=; [[ $1 == x87 ]] && { X=1; shift }
PY=$ROOT/.venv/bin/python
if [[ -n $EE_AOC ]]; then
  GAME=${EE_GAME:-$HOME/Games/EmpireEarth-AoC}; B=$ROOT/build/aoc; EXE=EE-AOC.exe; SP=aoc_; FIX=$ROOT/src/fix/aoc.c
  SHARED=(sxlrt233 dx7hrgame neoee mss32 mp3dec binkw32)
else
  GAME=${EE_GAME:-$HOME/Games/EmpireEarth}; B=$ROOT/build; EXE="Empire Earth.exe"; SP=; FIX=$ROOT/src/fix/ee.c
  SHARED=()
fi
grep -ho '^void sub_00[0-9A-F]\{6\}(void) {' $FIX | sed 's/void sub_\([0-9A-F]*\).*/\1/' | sort -u > $B/v3_opaque.txt   # the exe's only (DLL overrides pass through)
IMAGES=(
  "ee|$B/dlls/$EXE"
  "sxlrt233|$GAME/sxlrt233.dll"
  "lle|$B/dlls/Low-Level Engine.dll"
  "dx7hrdisplay|$B/dlls/DX7HRDisplay.dll"
  "dx7hrtnl|$B/dlls/DX7HRTnLDisplay.dll"
  "dx7hrgame|$B/dlls/DX7HRGame.dll"
  "default|$B/dlls/Default.dll"
  "tcpprotocol|$B/dlls/TCP Protocol.dll"
  "language|$B/dlls/Language.dll"
  "neoee|$B/dlls/neoee.dll"
  "drexmod|$B/dlls/dreXmod.dll"
  "mss32|$GAME/Mss32.dll"
  "mssmixer|$B/dlls/Miles Sound System Mixer.dll"
  "mp3dec|$GAME/redist/win32/Mp3dec.asi"
  "binkw32|$GAME/binkw32.dll"
)
fail=0
for spec in $IMAGES; do
  IFS='|' read name img <<< "$spec"
  (( $# )) && [[ ${@[(Ie)$name]} -eq 0 ]] && continue
  if (( ${SHARED[(Ie)$name]} )); then ln -sfn ../${name}_gen$G $B/${name}_gen$G; echo "link $name"; continue; fi
  [[ -f $img ]] || { echo "missing $img (tools/lift_all.sh first)"; fail=1; continue; }
  out=$B/${name}_gen$G
  seeds=$ROOT/analysis/seeds/$SP$name.json
  (
    rm -rf $out
    cd $ROOT/vendor/pcrecomp
    [[ -f $seeds ]] && export RECOMP_SEEDS=$seeds
    RECOMP_LIFT_V3=1 RECOMP_X87_STATIC=$X RECOMP_OPAQUE=$B/v3_opaque.txt \
      /usr/bin/time -p $PY -m tools "$img" --all -o $out > $B/lift${G}_$name.log 2>&1 \
      && echo "ok   $name $(grep -h 'v3:' $B/lift${G}_$name.log | head -2 | tr '\n' ' ')" || echo "FAIL $name ($B/lift${G}_$name.log)"
  ) &
done
wait
exit $fail
