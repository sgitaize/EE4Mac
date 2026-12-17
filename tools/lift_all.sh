#!/bin/zsh
# Rebases the game's DLLs (almost all want 0x10000000) into build/dlls and lifts
# every image with pcrecomp into build/<name>_gen2, in parallel. Logs: build/lift_<name>.log
#
#   tools/lift_all.sh [name …]     # without names: all images
#
#   EE_LIFT_PREP=1 tools/lift_all.sh   # only rebase/mark the images into build/dlls (for tools/lift_gen.sh)
#   EE_AOC=1 tools/lift_all.sh     # The Art of Conquest: ~/Games/EmpireEarth-AoC -> build/aoc/<name>_gen2;
#                                  # the DLLs it shares with the base game are links to build/<name>_gen2
set -e
ROOT=${EE_ROOT:-${0:A:h:h}}           # EE_ROOT: Arbeitsordner des Installers (installer/kit/build.sh)
PY=$ROOT/.venv/bin/python
if [[ -n $EE_AOC ]]; then
  G=${EE_GAME:-$HOME/Games/EmpireEarth-AoC}; B=$ROOT/build/aoc; EXE=EE-AOC.exe; SRC_EXE=EE-AOC.2022.exe; SP=aoc_
  SHARED=(sxlrt233 dx7hrgame neoee mss32 mp3dec binkw32)   # identical files (md5)
  MIXBASE=0x10B00000                       # its dreXmod spans 0x10700000..0x10AAC000
else
  G=${EE_GAME:-$HOME/Games/EmpireEarth}; B=$ROOT/build; EXE="Empire Earth.exe"; SRC_EXE="Empire Earth.2017.exe"; SP=
  SHARED=()
  MIXBASE=0x10800000
fi
mkdir -p $B/dlls
# the unpacked exe (the 2017 base game one declares .text as data, SecuROM removed): mark it as code
$PY $ROOT/tools/mark_code.py "$G/$SRC_EXE" "$B/dlls/$EXE" .text .cms_t > /dev/null

# name | source | new base (empty = keep)
IMAGES=(
  "ee|$B/dlls/$EXE|"                      # tools/mark_code.py (.text .cms_t), see STATUS.md
  "sxlrt233|$G/sxlrt233.dll|"
  "lle|$G/Low-Level Engine.dll|0x10200000"
  "dx7hrdisplay|$G/DX7HRDisplay.dll|0x10400000"
  "dx7hrtnl|$G/DX7HRTnLDisplay.dll|0x10440000"
  "dx7hrgame|$G/DX7HRGame.dll|0x10480000"
  "default|$G/Default.dll|0x10500000"
  "tcpprotocol|$G/TCP Protocol.dll|0x10540000"
  "language|$G/Language.dll|0x10580000"
  "neoee|$G/neoee.dll|0x10600000"
  "drexmod|$G/dreXmod.dll|0x10700000"
  "mss32|$G/Mss32.dll|"
  "mssmixer|$G/Miles Sound System Mixer.dll|$MIXBASE"
  "mp3dec|$G/redist/win32/Mp3dec.asi|"
  "binkw32|$G/binkw32.dll|"
)

for spec in $IMAGES; do
  IFS='|' read name src base <<< "$spec"
  (( $# )) && [[ ${@[(Ie)$name]} -eq 0 ]] && continue
  if (( ${SHARED[(Ie)$name]} )); then                  # the base game's lift
    ln -sfn ../${name}_gen2 $B/${name}_gen2
    [[ -n $base ]] && ln -sf ../../dlls/${src:t} "$B/dlls/${src:t}"
    echo "link $name"; continue
  fi
  img=$src
  if [[ -n $base ]]; then
    img=$B/dlls/${src:t}
    $PY $ROOT/tools/rebase_pe.py "$src" "$img" $base
  fi
  [[ -n $EE_LIFT_PREP ]] && continue                   # nur umbasieren (für tools/lift_gen.sh)
  seeds=$ROOT/analysis/seeds/$SP$name.json
  (
    cd $ROOT/vendor/pcrecomp
    [[ -f $seeds ]] && export RECOMP_SEEDS=$seeds
    /usr/bin/time -p $PY -m tools "$img" --all -o $B/${name}_gen2 > $B/lift_$name.log 2>&1 \
      && echo "ok   $name" || echo "FAIL $name ($B/lift_$name.log)"
  ) &
done
wait
