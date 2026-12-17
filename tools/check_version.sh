#!/bin/sh
# tools/check_version.sh [<tag>] - VERSION muss X.Y.Z oder X.Y.Z-beta.N / -rc.N sein (Vorabversion = Beta-Kanal des Updaters); mit <tag> (z. B. v1.0.0 oder refs/tags/v1.0.0) muss der Tag genau dazu passen.
# Die Datei VERSION ist die einzige Quelle der Versionsnummer (Kit, Setup, App, Updater); CI und Release prüfen das hier.
set -eu
cd "$(dirname "$0")/.."
v=$(tr -d ' \n' < VERSION)
echo "$v" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+(-(beta|rc)\.[0-9]+)?$' || { echo "check_version: VERSION ist nicht X.Y.Z[-beta.N|-rc.N]: '$v'" >&2; exit 1; }
if [ -n "${1:-}" ]; then
  t=${1#refs/tags/}
  [ "$t" = "v$v" ] || { echo "check_version: Tag '$t' passt nicht zu VERSION 'v$v'" >&2; exit 1; }
fi
echo "check_version: $v"
