#!/bin/sh
# tools/ci_kit.sh [--version <X.Y.Z>] - Kit und (unsigniertes) Installer-Paket aus einem frischen Klon bauen, ohne Spiel.
# Das ist der Bau-Job von .github/workflows/build.yml; lokal genauso aufrufbar (Apple Silicon, macOS 14+).
# Schritte: pcrecomp + dmusic holen (feste Stände) und patchen (patches/pcrecomp-ee.patch, patches/dmusic-ee.patch) → .venv
# (capstone, pefile, fest) → tools/build_deps.sh → tools/make_kit.sh → EE4MAC_VERSION=$ver tools/make_installer.sh --skip-kit.
# Ergebnis in build/release/: EE4Mac-Installer.pkg, EE4Mac-Kit-<v>.zip.
# Version: Standard Inhalt von VERSION. Umgebung: PYTHON (Standard python3.12), DEPS_TOOLS (cmake/ninja von woanders, s. build_deps.sh),
# PCRECOMP_URL / DMUSIC_URL (Tests gegen lokale Klone).
set -eu
cd "$(dirname "$0")/.."
ver=${EE4MAC_VERSION:-$(tr -d ' \n' < VERSION)}
[ "${1:-}" = --version ] && ver=${2:?--version X.Y.Z}
PCRECOMP_URL=${PCRECOMP_URL:-https://github.com/sp00nznet/pcrecomp}
PCRECOMP_REV=ef3f0da
DMUSIC_URL=${DMUSIC_URL:-https://github.com/GothicKit/dmusic}
DMUSIC_REV=b73b270
PY=${PYTHON:-python3.12}
t0=$(date +%s)
step() { echo "== [$(( $(date +%s) - t0 )) s] $*"; }
echo "$ver" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$' || { echo "ci_kit: Version muss X.Y.Z sein: $ver" >&2; exit 1; }
[ "$(uname -m)" = arm64 ] || { echo "ci_kit: nur Apple Silicon (arm64)" >&2; exit 1; }

# make_kit.sh baut aus den Commits der vendor-Ordner (git archive HEAD): der Patch wird deshalb lokal committiert
fetch() { # <name> <url> <rev> <patch>
    if [ ! -d "vendor/$1/.git" ]; then
        git clone -q "$2" "vendor/$1"
        git -C "vendor/$1" checkout -q "$3"
        git -C "vendor/$1" apply "../../patches/$4"
        git -C "vendor/$1" add -A
        git -C "vendor/$1" -c user.name=ci -c user.email=ci@invalid commit -q -m "EE4Mac: $4"
    else
        echo "vendor/$1 vorhanden – unverändert benutzt"
    fi
}
step "pcrecomp $PCRECOMP_REV + Patch, dmusic $DMUSIC_REV + Patch"
mkdir -p vendor
fetch pcrecomp "$PCRECOMP_URL" "$PCRECOMP_REV" pcrecomp-ee.patch
fetch dmusic "$DMUSIC_URL" "$DMUSIC_REV" dmusic-ee.patch

step "Python-Umgebung ($PY)"
if [ ! -x .venv/bin/python ]; then
    "$PY" -m venv .venv
    .venv/bin/pip install -q --disable-pip-version-check capstone==5.0.9 pefile==2024.8.26
fi
.venv/bin/python -c 'import capstone, pefile; print("capstone", capstone.__version__, "pefile", pefile.__version__)'

step "Bibliotheken (tools/build_deps.sh)"
tools/build_deps.sh

step "Kit (tools/make_kit.sh)"
EE4MAC_VERSION=$ver tools/make_kit.sh build/kit

step "Installer-Paket (unsigniert)"
EE4MAC_VERSION=$ver tools/make_installer.sh --skip-kit

step "fertig"
ls -l build/release
