#!/bin/sh
# tools/check_export.sh [<ordner>] - Prüfungen für das öffentliche EE4Mac-Repo (Standard: aktueller Ordner).
# Läuft am Ende von tools/export_release.sh und in GitHub Actions (.github/workflows/build.yml):
#   1. keine Spiel-/NeoEE-Dateien (EXE/DLL/SSA/BIK/DLS/…), kein gelifteter Code
#   2. Bundle-IDs nur de.sgitaize.ee4mac*
#   3. Pflichtdateien (LICENSE, README.md, README.en.md, CHANGELOG.md, VERSION X.Y.Z, .gitignore) und das Banner aus der README
#   4. Geheimnisse: gitleaks (GITLEAKS=<programm> oder im PATH), sonst Muster-Suche
# Exit 0 = alles grün.
set -eu
dst=${1:-.}
[ -d "$dst" ] || { echo "check_export: $dst fehlt" >&2; exit 1; }
fail=0

if find "$dst" -path "$dst/.git" -prune -o \( -iname '*.exe' -o -iname '*.dll' -o -iname '*.ssa' -o -iname '*.bik' -o -iname '*.dls' \
        -o -iname '*.asi' -o -name 'recomp_[0-9]*.c' -o -name 'recomp_funcs.h' -o -iname '*neoee*setup*' \) -print | grep .; then
  echo "check_export: Spieldateien, NeoEE-Dateien oder gelifteter Code gefunden (s. o.)" >&2; fail=1
fi

if grep -rnoE '(de|com|org|net|local)\.[a-z0-9-]+\.ee4mac[a-z0-9.-]*' --exclude-dir=.git "$dst" \
     | grep -vE ':de\.(sgitaize|simongutjahr)\.ee4mac'; then
  echo "check_export: unerwartete Bundle-ID (s. o.)" >&2; fail=1
fi

for f in LICENSE README.md README.en.md CHANGELOG.md .gitignore VERSION; do [ -s "$dst/$f" ] || { echo "check_export: $f fehlt" >&2; fail=1; }; done
if [ -s "$dst/VERSION" ] && ! tr -d ' \n' < "$dst/VERSION" | grep -Eq  '^[0-9]+\.[0-9]+\.[0-9]+(-(beta|rc)\.[0-9]+)?$'; then
  echo "check_export: VERSION ist nicht X.Y.Z[-beta.N|-rc.N]" >&2; fail=1
fi
# Bilder, die die READMEs einbinden, müssen im Repo liegen
for r in README.md README.en.md; do
  [ -f "$dst/$r" ] || continue
  grep -oE '(src|href)="[^"]+\.(png|svg|jpg)"|\]\([^)]+\.(png|svg|jpg)\)' "$dst/$r" | sed -E 's/^(src|href)="//; s/"$//; s/^\]\(//; s/\)$//' | while read -r img; do
    case "$img" in http*) continue ;; esac
    [ -f "$dst/$img" ] || { echo "check_export: $r bindet $img ein, die Datei fehlt" >&2; exit 1; }
  done || fail=1
done

GL=${GITLEAKS:-$(command -v gitleaks 2>/dev/null || true)}
if [ -n "$GL" ]; then
  "$GL" dir --no-banner --redact "$dst" >&2 || { echo "check_export: gitleaks hat etwas gefunden" >&2; fail=1; }
else
  echo "check_export: Hinweis: gitleaks nicht installiert, Geheimnis-Suche nur per Muster" >&2
  if grep -rInE 'BEGIN [A-Z ]*PRIVATE KEY|gh[pousr]_[A-Za-z0-9]{30,}|AKIA[0-9A-Z]{16}|xox[bp]-[0-9A-Za-z-]{20,}' \
       --exclude-dir=.git "$dst"; then
    echo "check_export: mögliches Geheimnis gefunden (s. o.)" >&2; fail=1
  fi
fi

[ $fail = 0 ] && echo "check_export: grün ($dst)"
exit $fail
