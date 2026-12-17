#!/bin/bash
# prepare_game.sh - baut aus den Installern des Spielers die beiden Spielordner
#   <ziel>/EmpireEarth  und  <ziel>/EmpireEarth-AoC
# so, wie sie heute von Hand in ~/Games liegen (Rezept: docs/NEOEE-INSTALL.md).
# innoextract: mitgeliefert (Kit bin/innoextract, tools/build_innoextract.sh) oder $INNOEXTRACT oder PATH.
# Nur innoextract + Shell-Bordmittel (bash 3.2, shasum, find, cp, grep, awk). Es wird nichts ausgefuehrt.
#
#   tools/prepare_game.sh --check gog|neoee|german DATEI     (Schnellpruefung einer Eingabe, siehe unten)
#   tools/prepare_game.sh --neoee NeoEE_Setup.exe --lang de|en [--gog SETUP.exe|ORDNER]
#                         [--german-patch EmpireEarth_GerPatchV2.exe] [--langset 1|2]
#                         [--work ARBEITSORDNER] [--keep-work] --out ZIELORDNER
#
#   --neoee         NeoEE_Setup.exe (v2.0.0.5, Setup 1.7.2), Pflicht. Enthaelt das komplette Spiel (Daten + Binaries).
#   --lang          Spielsprache: de, en (spaeter: es fr it ko pl pt-BR ru zh-CN zh-TW; deren Sprachdaten laedt NeoEE
#                   online nach, das Skript legt dafuer nur Language.dll und die Lobby-cfg).
#   --gog           Besitznachweis/Gegenprobe: GOG-Installer (setup_empire_earth_gold_*.exe) oder ein installierter
#                   Ordner (GOG/Steam/CD; enthaelt "Empire Earth"/"Empire Earth - The Art of Conquest"). Es werden die
#                   Spiel-ID geprueft (nur Installer) und die Hashes der Basisdateien gegen das Ergebnis verglichen.
#   --german-patch  EmpireEarth_GerPatchV2.exe, nur mit --lang de: deutsche data.ssa, Kampagnen, Intro-Video.
#   --langset       1 (Voreinstellung = heutiger Stand): Language.dll aus dem ersten Dateisatz des NeoEE-Skripts;
#                   2 = zweiter Satz (das, was NeoEE unter Windows zuletzt ueberschreibt).
#   --work          Arbeitsordner fuer die Entpackung (Voreinstellung: <ziel>/.work), --keep-work behaelt ihn.
set -eu
export LC_ALL=C

die() { echo "FEHLER: $*" >&2; exit 1; }
say() { echo "[prepare_game] $*"; }

# innoextract: $INNOEXTRACT, sonst das mitgelieferte (Kit: ../bin/innoextract bzw. build/innoextract/), sonst PATH.
HERE=$(cd "$(dirname "$0")" && pwd)
IX=${INNOEXTRACT:-}
if [ -z "$IX" ]; then
  for c in "$HERE/../bin/innoextract" "$HERE/../build/innoextract/innoextract"; do [ -x "$c" ] && { IX=$c; break; }; done
fi
[ -n "$IX" ] || IX=$(command -v innoextract || true)
[ -n "$IX" ] && [ -x "$IX" ] || die "innoextract nicht gefunden (im Kit: bin/innoextract)"
innoextract() { "$IX" "$@"; }

# --check gog|neoee|german DATEI|ORDNER: schnelle Pruefung einer Eingabe (Sekundenbruchteile), fuer die Setup-App.
# Ausgabe: eine Zeile "OK <Text>" (Exit 0) oder "FEHLER <Text>" (Exit 1); Texte deutsch, die App zeigt sie an.
if [ "${1:-}" = --check ]; then
  kind=${2:-}; f=${3:-}
  bad() { echo "FEHLER $*"; exit 1; }
  [ -e "$f" ] || bad "Datei nicht gefunden."
  case $kind in
    gog)
      if [ -d "$f" ]; then
        d=$f; [ -d "$d/Empire Earth" ] || d=$f/app
        [ -d "$d/Empire Earth" ] || [ -d "$f/EmpireEarth" ] || bad "Im Ordner fehlt der Unterordner 'Empire Earth' (installierter GOG-Ordner)."
        [ -d "$d/Empire Earth - The Art of Conquest" ] || bad "Der Ordner enthaelt 'Zeitalter der Eroberungen' nicht (Gold Edition noetig)."
        echo "OK installierter Ordner (Grundspiel + Zeitalter der Eroberungen)"; exit 0
      fi
      out=$(innoextract --gog-game-id "$f" 2>&1) || bad "Das ist kein GOG-Installer (kein Inno-Setup-Programm)."
      id=$(echo "$out" | grep -Eo 'game ID is [0-9]+' | grep -Eo '[0-9]+' || true)
      [ -n "$id" ] || bad "Das ist kein GOG-Installer (keine GOG-Spiel-ID gefunden)."
      [ "$id" = 1207658777 ] || bad "Das ist ein GOG-Installer eines anderen Spiels (ID $id). Benoetigt: Empire Earth Gold Edition (1207658777)."
      sz=$(stat -f %z "$f" 2>/dev/null || stat -c %s "$f")
      b=${f%.exe}
      if [ "$sz" -lt 300000000 ] && ! ls "$b"-*.bin >/dev/null 2>&1; then bad "Die zugehoerigen .bin-Dateien (setup_..-1.bin) fehlen neben dem Installer."; fi
      echo "OK GOG-Installer Empire Earth Gold Edition erkannt"; exit 0;;
    neoee)
      l=$(innoextract -l -s "$f" 2>/dev/null) || bad "Das ist kein Inno-Setup-Installer. Benoetigt wird NeoEE_Setup.exe von neoee.net."
      echo "$l" | grep -q '^app/Empire Earth/Empire Earth.exe$' && echo "$l" | grep -q '^app/Empire Earth - The Art of Conquest/EE-AOC.exe$' \
        || bad "Das ist nicht NeoEE_Setup.exe (Spieldateien fehlen). Bitte NeoEE_Setup.exe von neoee.net laden."
      echo "OK NeoEE-Installer erkannt (Version wird beim Vorbereiten geprueft: 2.0.0.5)"; exit 0;;
    german)
      l=$(innoextract -l -s "$f" 2>/dev/null) || bad "Das ist kein Inno-Setup-Installer. Benoetigt wird EmpireEarth_GerPatchV2.exe."
      echo "$l" | grep -q '^app/Empire Earth/Data/data.ssa$' && ! echo "$l" | grep -q 'EE-AOC.exe' \
        || bad "Das ist nicht der German Patch V2 (EmpireEarth_GerPatchV2.exe)."
      echo "OK German Patch erkannt"; exit 0;;
    *) bad "unbekannte Pruefart $kind";;
  esac
fi

NEOEE= GOG= GER= LANGC= OUT= WORK= KEEP=0 LANGSET=1
while [ $# -gt 0 ]; do
  case "$1" in
    --neoee) NEOEE=$2; shift 2;;
    --gog) GOG=$2; shift 2;;
    --german-patch) GER=$2; shift 2;;
    --lang) LANGC=$2; shift 2;;
    --langset) LANGSET=$2; shift 2;;
    --out) OUT=$2; shift 2;;
    --work) WORK=$2; shift 2;;
    --keep-work) KEEP=1; shift;;
    -h|--help) sed -n '2,24p' "$0"; exit 0;;
    *) die "unbekannte Option $1";;
  esac
done
[ -n "$NEOEE" ] || die "NeoEE_Setup.exe fehlt (--neoee <Datei>, Download: https://www.neoee.net)"
[ -f "$NEOEE" ] || die "NeoEE_Setup.exe nicht gefunden: $NEOEE (Download: https://www.neoee.net)"
[ -n "$OUT" ] || die "--out <Zielordner> fehlt"
case "$LANGC" in de|en|es|fr|it|ko|pl|pt-BR|ru|zh-CN|zh-TW) ;; *) die "--lang de|en|... erwartet";; esac
[ "$LANGSET" = 1 ] || [ "$LANGSET" = 2 ] || die "--langset 1|2"
[ -z "$GER" ] || [ "$LANGC" = de ] || die "--german-patch nur mit --lang de"
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
[ -n "$WORK" ] || WORK=$OUT/.work
mkdir -p "$WORK"; WORK=$(cd "$WORK" && pwd)

sha1() { shasum -a 1 "$1" | awk '{print $1}'; }

# --- Tabelle: sprachabhaengige Dateien des NeoEE-Skripts (SHA-1 aus den Setup-Daten) ---------------------------------
# Sprache Schluessel Satz SHA-1.  Satz 1/2: das Skript installiert beide nacheinander (der zweite ueberschreibt den ersten).
LANGTABLE='
de EE_LANGDLL 1 5a3db6ae9caa34723e273e2a216bfb510127caaf
de EE_LANGDLL 2 6046a025c72971db9c0e36df62bfada70fe57f8d
de AOC_LANGDLL 1 52275fe941678993d8eab54d6f0eda49c93b4d7a
de AOC_LANGDLL 2 d263da1c502a86133913581dc9de68f6c8da75ea
de GAMERES 1 cf56889e443d0e01ff86f3a5976f26de9bc0e5a1
de LOBBYRES 1 f12055b6deb0605808cc2f9e81376ec33c14756b
de WONSTATUS 1 ec8624c36104b0c2244f2a84db4d74bdf0b1049a
en EE_LANGDLL 1 ed5ff46b199d7e8e5215f12d47695f9a22ccb418
en EE_LANGDLL 2 bd4541b183d547d142503353a7481324c227aac6
en AOC_LANGDLL 1 a31ace4e6808d281a2ee4c5ed32a3e016fadc085
en AOC_LANGDLL 2 c150f561c2dba26ffe6ebe05812f5752f946461f
en GAMERES 1 85268b19d3453c7417a341353a92d3ce9208f21e
en LOBBYRES 1 0fe33a19805952a4829beaa65d085c192f9b57ed
en WONSTATUS 1 ed636c5887800a3a895c06ddb6e6b51faac493e2
es EE_LANGDLL 1 b3814c22c1fc42a76a2f97b06fa4b92c0c6662b3
es EE_LANGDLL 2 257b34849910cad4ef275f57d25c5f03a888956d
es AOC_LANGDLL 1 f472ec2368da03c44d4f1926797f08c576e046ef
es AOC_LANGDLL 2 fbe74ed06227ef9016411ba7b00224daa32cc769
es GAMERES 1 7b658adbd714b437da28c220b14b34595a80be9a
es LOBBYRES 1 1eb9a303b1fd15d11c2054bd427dee9cf5943651
es WONSTATUS 1 3db415b1b8e428b5f2ec127752e95e39bb822c53
fr EE_LANGDLL 1 4add3931edeff028ffa8fd28b5ba6e67115e3a9b
fr EE_LANGDLL 2 733d37200c02ff08b3ed88357be966178b87cfe7
fr AOC_LANGDLL 1 a9cb97a1498e93f1d5d525822d6ff23788e172c9
fr AOC_LANGDLL 2 6448aa77895e41ddeb62ebd6f0869fcb30de236a
fr GAMERES 1 0ce3996d3d93c47ec6e407e0f1cb915307ea02ac
fr LOBBYRES 1 3c58f2135e0472bb08ec5456fff0c3ed583e5d54
fr WONSTATUS 1 6997b6885f16fdf9f6b38028b04ff6dd41bc2674
it EE_LANGDLL 1 c5352d99aca46afad106ab11e28686a50bdf97aa
it EE_LANGDLL 2 6744132a768e560d9d2dec016ba0b06dee7eff65
it AOC_LANGDLL 1 9ab3ed752ec0705342f2b7abb866ea5175cbd955
it AOC_LANGDLL 2 27e57077542f79cef19a9f0615b3da84faac0a33
it GAMERES 1 e81767c669db0996ddd9cefbfce0eb5172890630
it LOBBYRES 1 9d07dac5246334a45db880e631b273fa3bc3433f
it WONSTATUS 1 f9b25735eab4ded2b3d08758ee7694464eb0af76
ko EE_LANGDLL 1 1cfe4d0040b817ce402faf19e27e8113e8c9fe69
ko EE_LANGDLL 2 7efd21075fe00fc88a7455693126ad1a8a338c0b
ko AOC_LANGDLL 1 1cfe4d0040b817ce402faf19e27e8113e8c9fe69
ko AOC_LANGDLL 2 7efd21075fe00fc88a7455693126ad1a8a338c0b
ko GAMERES 1 4709fbedefd1f0e1b92dab23e7a5f906ebf59673
ko LOBBYRES 1 e0e866013602088e78248bfbe8e131d8c4bc9130
ko WONSTATUS 1 ba6c5ee927b267c98eaf405356c186fe91483862
pl EE_LANGDLL 1 f6d9b565fae30896cf046d38053ab8ea7a65b0e4
pl EE_LANGDLL 2 6cf74bd947f648cae143543151a99ea764fcaf2f
pl AOC_LANGDLL 1 d4167cf51af9fa4857b8eb4b20b4600028e9b778
pl AOC_LANGDLL 2 a13cacfff829c6ad5e573b0dd311867ebfe8168a
pl GAMERES 1 af5209ea8cd00a2c6a52719e3202c4d99e2d5af0
pl LOBBYRES 1 65c94dbe4d5188080ed6c6e57e08b732d385813c
pl WONSTATUS 1 719e520d16f9dda843b26a2e6e18201240c3329a
pt-BR EE_LANGDLL 1 52a45d511fa7045b7cd271f0f0819aa9906292d4
pt-BR EE_LANGDLL 2 4552d5dfa5f0b6acd5c606a8fd3fe103f83e8ff4
pt-BR AOC_LANGDLL 1 0c4640f5654ba80206c40ad5f7454e2c84f8c3d8
pt-BR AOC_LANGDLL 2 91633a9f03316d6a2e7a81536a4a2670a5080e09
pt-BR GAMERES 1 1df59b7b3798f90553e8c95760276369547d1818
pt-BR LOBBYRES 1 ff0e237a09d95c657c430f6b7e9591849862b1e5
pt-BR WONSTATUS 1 f7703202801f79c63a6319e8695d7705c8456979
ru EE_LANGDLL 1 334bef67d6686d45b67e578847308f4f3fb24d45
ru EE_LANGDLL 2 2710e055bd7a6a9baf6819de9f2ab44502d624d6
ru AOC_LANGDLL 1 080afa990ab57c0d1ec0bd04adb8dacd5c6f6b32
ru AOC_LANGDLL 2 265001fd307df7121beb0fde675bd70d254f979c
ru GAMERES 1 e1c3dfc45e76b9185ac9a24a77af6b8e6d1687c7
ru LOBBYRES 1 aa88781d19debba178187a2b72ab9289848e1997
ru WONSTATUS 1 2d8c0c40756aa182b6896fc771b307d84b841d5c
zh-CN EE_LANGDLL 1 ea2c9b9df8a67f2245886705abe206f6f37af527
zh-CN EE_LANGDLL 2 9301590598df696a5f113417a6b9b2cdc7b4fccd
zh-CN AOC_LANGDLL 1 cd5309bec8994cc4c66a6ddcfbc4019766274c79
zh-CN AOC_LANGDLL 2 d25b3c6b6527abf6929a69e2dded98cdb1f328d3
zh-CN GAMERES 1 664aede90847163f0749ad2edcf49cd2ac6d99b9
zh-CN LOBBYRES 1 738410df8033fccba2763cd38dd2d11ad67d74c4
zh-CN WONSTATUS 1 845d3704ad9204d542a05de4c593e4a7834966d8
zh-TW EE_LANGDLL 1 1e2ea45fb0b58731ed322584919dafa785deb30e
zh-TW EE_LANGDLL 2 9979fe71012de424a740d6ffc9f3df6bffcc4c42
zh-TW AOC_LANGDLL 1 05689ec3c3d323685ddbae158ba3d0127a29c106
zh-TW AOC_LANGDLL 2 72439966e4309a50643be4c3adace52fd78d05ec
zh-TW GAMERES 1 664aede90847163f0749ad2edcf49cd2ac6d99b9
zh-TW LOBBYRES 1 738410df8033fccba2763cd38dd2d11ad67d74c4
zh-TW WONSTATUS 1 845d3704ad9204d542a05de4c593e4a7834966d8
'

lang_sha() { # key satz
  echo "$LANGTABLE" | awk -v l="$LANGC" -v k="$1" -v s="$2" '$1==l && $2==k && $3==s {print $4; exit}'
}

# findet in <ordner> die Datei <name> oder <name>$N / <name>#komp mit dem gesuchten SHA-1
pick() { # ordner name sha
  local d=$1 n=$2 want=$3 f
  for f in "$d/$n" "$d/$n"\$* "$d/$n"#*; do
    [ -f "$f" ] || continue
    [ "$(sha1 "$f")" = "$want" ] && { echo "$f"; return 0; }
  done
  return 1
}

# --- 1. Besitznachweis / Gegenprobe (optional) -------------------------------------------------------------------------
GOGDIR=
if [ -n "$GOG" ]; then
  if [ -d "$GOG" ]; then
    GOGDIR=$GOG
  elif [ -f "$GOG" ]; then
    id=$(innoextract --gog-game-id "$GOG" 2>/dev/null | grep -Eo '[0-9]{6,}' | head -1 || true)
    [ "$id" = 1207658777 ] || die "$GOG ist nicht der GOG-Installer von Empire Earth Gold (Spiel-ID 1207658777, gefunden: '${id:-keine}')"
    say "GOG-Installer erkannt (ID $id), entpacke ..."
    rm -rf "$WORK/gog"; mkdir -p "$WORK/gog"
    innoextract -s -m -d "$WORK/gog" "$GOG" >/dev/null
    GOGDIR=$WORK/gog
  else
    die "--gog: weder Datei noch Ordner"
  fi
  [ -d "$GOGDIR/Empire Earth" ] || [ -d "$GOGDIR/app/Empire Earth" ] || die "kein 'Empire Earth'-Ordner in $GOGDIR"
  [ -d "$GOGDIR/Empire Earth" ] || GOGDIR=$GOGDIR/app
fi

# --- 2. NeoEE entpacken ------------------------------------------------------------------------------------------------
say "entpacke NeoEE (dauert etwa eine Minute) ..."
rm -rf "$WORK/neo"; mkdir -p "$WORK/neo"
innoextract -s --collisions=rename -d "$WORK/neo" "$NEOEE" >/dev/null
N=$WORK/neo/app
[ -d "$N/Empire Earth" ] && [ -d "$N/Empire Earth - The Art of Conquest" ] || die "Das ist nicht NeoEE_Setup.exe (Spieldateien fehlen). Bitte NeoEE_Setup.exe von https://www.neoee.net laden."
# NeoEE v2.0.0.5 erkennen: die 2017er Basis-exe ($0) hat diesen SHA-1
pick "$N/Empire Earth" "Empire Earth.exe" 9eb376e16e6aab5bcad2ed864816ded9c4a935b4 >/dev/null || die "Das ist nicht NeoEE 2.0.0.5. Bitte NeoEE_Setup.exe (Version 2.0.0.5) von https://www.neoee.net verwenden - neuere oder andere Versionen werden noch nicht unterstuetzt."

# --- 3. Ordner anlegen: alle Dateien mit dem Namen, den innoextract dem letzten Treffer gibt -----------------------------
# (die Dateien aus den Spielordnern; Tools/ und die Setup-Hilfsdateien werden nicht gebraucht.)
EE=$OUT/EmpireEarth; AOC=$OUT/EmpireEarth-AoC
rm -rf "$EE" "$AOC"
cp -Rp "$N/Empire Earth" "$EE"
cp -Rp "$N/Empire Earth - The Art of Conquest" "$AOC"
for d in "$EE" "$AOC"; do
  find "$d" -type f \( -name '*$[0-9]*' -o -name '*#game*' -o -name '*#gameaoc*' \) -delete
done

# --- 4. Sprachdateien ---------------------------------------------------------------------------------------------------
say "Sprache $LANGC (Language.dll-Satz $LANGSET)"
put() { # quelldatei zielordner relativer_zielpfad
  mkdir -p "$(dirname "$2/$3")"; cp -p "$1" "$2/$3"
}
need() { # gibt Pfad aus oder bricht ab
  local r; r=$(pick "$@") || die "Datei nicht gefunden: $2 (SHA-1 $3) - passt NeoEE_Setup.exe?"; echo "$r"
}
RES='Data/WONLobby Resources'
for g in "$EE:Empire Earth:EE_LANGDLL" "$AOC:Empire Earth - The Art of Conquest:AOC_LANGDLL"; do
  dest=${g%%:*}; rest=${g#*:}; src=${rest%%:*}; key=${rest#*:}
  s=$(lang_sha "$key" "$LANGSET"); [ -n "$s" ] || die "Sprache $LANGC fehlt in der Tabelle"
  put "$(need "$N/$src" Language.dll "$s")" "$dest" Language.dll
  # NeoEEs eigene Sprachueberlagerung (Data/Languages/<sprache>): Lobby-cfg und NeoEE-Texte
  [ -f "$N/$src/Data/Languages/$LANGC/WONLobby.cfg" ] || die "Data/Languages/$LANGC fehlt"
  put "$N/$src/Data/Languages/$LANGC/WONLobby.cfg" "$dest" WONLobby.cfg
  put "$N/$src/Data/Languages/$LANGC/$RES/_NeoEEResource.cfg" "$dest" "$RES/_NeoEEResource.cfg"
  for f in _GameResource.cfg:GAMERES _LobbyResource.cfg:LOBBYRES _WONStatus.cfg:WONSTATUS; do
    n=${f%%:*}; k=${f#*:}
    put "$(need "$N/$src/$RES" "$n" "$(lang_sha "$k" 1)")" "$dest" "$RES/$n"
  done
done

# --- 5. entpackte Basis-exen (die Rekompilierung liftet diese, nicht die verpackten 2022er) --------------------------------
put "$(need "$N/Empire Earth" "Empire Earth.exe" 9eb376e16e6aab5bcad2ed864816ded9c4a935b4)" "$EE" "Empire Earth.2017.exe"
put "$(need "$N/Empire Earth - The Art of Conquest" "EE-AOC.exe" d98db559b6b6f85f9f599bc09953202340d0ef76)" "$AOC" "EE-AOC.2022.exe"

# --- 6. AoC-Lobby: bkg_german.jpg (liegt nur im Grundspiel, _GameResource.cfg will es bei allen Nicht-EEAOC-Produkten) ---------
put "$EE/$RES/Images/bkg_german.jpg" "$AOC" "$RES/Images/bkg_german.jpg"

# --- 7. German Patch V2 (nur de): deutsche Sprachdaten ----------------------------------------------------------------------
if [ -n "$GER" ]; then
  [ -f "$GER" ] || die "German Patch nicht gefunden: $GER"
  say "entpacke German Patch ..."
  rm -rf "$WORK/ger"; mkdir -p "$WORK/ger"
  innoextract -s -m -d "$WORK/ger" "$GER" >/dev/null
  G=$WORK/ger/app
  [ -d "$G/Empire Earth" ] || die "kein German Patch: app/Empire Earth fehlt"
  for pair in "$EE:Empire Earth" "$AOC:Empire Earth - The Art of Conquest"; do
    dest=${pair%%:*}; src=${pair#*:}
    ( cd "$G/$src" && find Data/data.ssa Data/Campaigns Data/Movies -type f \( -name '*.ssa' -o -name '*.bik' \) 2>/dev/null ) |
    while IFS= read -r rel; do put "$G/$src/$rel" "$dest" "$rel"; done
  done
else
  [ "$LANGC" != de ] || say "Hinweis: ohne --german-patch bleiben Sprachausgabe, Intro und Kampagnen englisch (deutsche Menues und Texte kommen aus Language.dll)"
fi

# --- 8. Gegenprobe gegen die Originalinstallation ---------------------------------------------------------------------------
if [ -n "$GOGDIR" ]; then
  for pair in "$EE:Empire Earth" "$AOC:Empire Earth - The Art of Conquest"; do
    dest=${pair%%:*}; src=${pair#*:}
    [ -d "$GOGDIR/$src" ] || continue
    same=0; diff=0; missing=0
    while IFS= read -r rel; do
      if [ -f "$dest/$rel" ]; then
        if [ "$(sha1 "$GOGDIR/$src/$rel")" = "$(sha1 "$dest/$rel")" ]; then same=$((same+1)); else diff=$((diff+1)); fi
      else missing=$((missing+1)); fi
    done < <(cd "$GOGDIR/$src" && find . -type f | sed 's|^\./||')
    say "Gegenprobe $src: identisch $same, abweichend $diff (erwartet: exe, Language.dll, Lobby-cfg, Skins), fehlt im Ergebnis $missing (erwartet: Windows-Werkzeuge ddraw.dll, dxcfg.exe, ...)"
    [ "$same" -ge 240 ] || die "weniger als 240 Dateien stimmen mit der Originalinstallation ueberein - falsche/fremde Version?"
  done
else
  say "Hinweis: kein --gog angegeben, Besitz/Version der Basisdaten nicht geprueft"
fi

[ "$KEEP" = 1 ] || rm -rf "$WORK"
say "fertig: $EE und $AOC"
