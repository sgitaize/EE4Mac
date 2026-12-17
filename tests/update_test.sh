#!/bin/sh
# tests/update_test.sh [<launcher>] - Updater-Logik des Launchers gegen Fake-Release-JSON (kein Netz, kein Fenster, kein Spiel).
# Quelle per EE4MAC_UPDATE_API (Datei oder URL), installierte Version per --installed. Baut den Launcher bei Bedarf nach build/launcher.
set -u
cd "$(dirname "$0")/.."
L=${1:-build/launcher}
[ -x "$L" ] || tools/build_launcher.sh >/dev/null
T=$(mktemp -d); trap '{ kill $SRV; wait $SRV; } 2>/dev/null; rm -rf "$T"' EXIT
fail=0
printf 'EE4Mac-Testpaket\n' > "$T/EE4Mac-Installer.pkg"
SUM=$(shasum -a 256 "$T/EE4Mac-Installer.pkg" | cut -d' ' -f1)
rel() { # <tag> <digest> [extra]
  cat > "$T/rel.json" <<J
{"tag_name":"$1","name":"EE4Mac $1","body":"Testrelease","html_url":"https://example.invalid/r","draft":false,
 "assets":[{"name":"EE4Mac-Installer.pkg","size":17,"browser_download_url":"file://$T/EE4Mac-Installer.pkg","digest":"$2"}]}
J
}
check() { # <name> <erwartet-Teilstring> <Ausgabe>
  case "$3" in *"$2"*) echo "ok   $1" ;; *) echo "FAIL $1: erwartet '$2', bekommen '$3'"; fail=1 ;; esac
}
run() { EE4MAC_UPDATE_API="$T/rel.json" EE4MAC_DOWNLOAD_DIR="$T/dl" "$L" --check-update "$@" 2>&1; }

rel v1.1.0 "sha256:$SUM"
check "neuere Version"        "result: newer latest=1.1.0 installed=1.0.0" "$(run --installed 1.0.0)"
check "gleiche Version"       "result: same"   "$(run --installed 1.1.0)"
check "aeltere Version (Entwickler neuer)" "result: ahead" "$(run --installed 1.2.0)"
check "Entwicklerstand"       "result: unknown" "$(run --installed dev)"
check "1.10 > 1.9 (numerisch)" "result: newer" "$( rel v1.10.0 ""; run --installed 1.9.0)"
rel v1.0.0 ""; check "Vorabversion 1.0.0-rc1 < 1.0.0" "result: newer" "$(run --installed 1.0.0-rc1)"
rel v1.0.0-rc1 ""; check "1.0.0 > 1.0.0-rc1 (Release ist Vorabversion, Kanal beta)" "result: ahead" "$(run --installed 1.0.0 --channel beta)"
rel v1.1.0 "sha256:$SUM"
out=$(run --installed 1.0.0 --download); check "Download + Pruefsumme ok" "downloaded:" "$out"
[ "$(cat "$T/dl/EE4Mac-Installer.pkg" 2>/dev/null)" = EE4Mac-Testpaket ] && echo "ok   Datei liegt im Zielordner" || { echo "FAIL Datei fehlt"; fail=1; }
rel v1.1.0 "sha256:0000000000000000000000000000000000000000000000000000000000000000"
out=$(run --installed 1.0.0 --download); check "falsche Pruefsumme -> failure: digest" "failure: digest" "$out"
[ ! -e "$T/dl/EE4Mac-Installer.pkg" ] && echo "ok   Datei bei falscher Pruefsumme geloescht" || { echo "FAIL Datei blieb liegen"; fail=1; }
rel v1.1.0 ""; out=$(run --installed 1.0.0 --download); check "ohne Pruefsumme: Download ok" "downloaded:" "$out"
echo '{"draft":true,"tag_name":"v9.9.9"}' > "$T/rel.json"; check "Entwurf wird ignoriert (format)" "failure: format" "$(run --installed 1.0.0)"
echo 'kein json' > "$T/rel.json"; check "kaputtes JSON" "failure: format" "$(run --installed 1.0.0)"
check "Datei fehlt" "failure: notFound" "$(EE4MAC_UPDATE_API="$T/gibtsnicht.json" "$L" --check-update --installed 1.0.0 2>&1)"
# Kanaele: Liste wie /releases?per_page=20 (Tag:prerelease:draft je Eintrag)
lst() {
  { printf '['; sep=; for e in "$@"; do
      t=${e%%:*}; r=${e#*:}; p=${r%%:*}; d=${r#*:}
      printf '%s{"tag_name":"%s","name":"EE4Mac %s","body":"x","html_url":"https://example.invalid/%s","prerelease":%s,"draft":%s,"assets":[]}' "$sep" "$t" "$t" "$t" "$p" "$d"; sep=,
    done; printf ']'; } > "$T/rel.json"
}
chrun() { EE4MAC_UPDATE_API="$T/rel.json" "$L" --check-update "$@" 2>&1; }
lst v1.0.0:false:false v1.1.0-beta.2:true:false v1.1.0-beta.10:true:false v1.0.1:false:false
check "stabil ignoriert Vorabversionen"          "latest=1.0.1 installed=1.0.0 asset=- sha256=- pre=false channel=stable" "$(chrun --installed 1.0.0 --channel stable)"
check "beta nimmt hoeheres Prerelease (beta.10 > beta.2)" "result: newer latest=1.1.0-beta.10 installed=1.0.0 asset=- sha256=- pre=true channel=beta" "$(chrun --installed 1.0.0 --channel beta)"
check "beta: stabil ist hoeher als Prerelease"   "latest=1.2.0 " "$(lst v1.2.0:false:false v1.2.0-beta.3:true:false v1.1.9:false:false; chrun --installed 1.0.0 --channel beta)"
check "Beta-Nutzer im Stabil-Kanal: 1.1.0 > beta.2" "result: newer latest=1.1.0 " "$(lst v1.1.0:false:false v1.1.0-beta.2:true:false; chrun --installed 1.1.0-beta.2 --channel stable)"
check "Beta-Nutzer im Stabil-Kanal: nur Prerelease -> notFound" "failure: notFound" "$(lst v1.1.0-beta.3:true:false; chrun --installed 1.1.0-beta.2 --channel stable)"
check "Beta-Nutzer im Beta-Kanal: beta.3 neuer"  "result: newer latest=1.1.0-beta.3 " "$(chrun --installed 1.1.0-beta.2 --channel beta)"
check "gleiche Version (Beta)"                   "result: same latest=1.1.0-beta.3 " "$(chrun --installed 1.1.0-beta.3 --channel beta)"
check "Beta-Release im Stabil-Kanal: ahead"      "result: ahead latest=1.0.0 " "$(lst v1.0.0:false:false v1.1.0-beta.3:true:false; chrun --installed 1.1.0-beta.3 --channel stable)"
check "Drafts werden ignoriert (Liste)"          "latest=1.0.0 " "$(lst v9.9.9:false:true v1.0.0:false:false v9.0.0-beta.1:true:true; chrun --installed 0.9.0 --channel beta)"
check "nur Drafts -> notFound"                   "failure: notFound" "$(lst v9.9.9:false:true; chrun --installed 1.0.0 --channel beta)"
check "leere Liste -> notFound (stabil)"         "failure: notFound" "$(echo '[]' > "$T/rel.json"; chrun --installed 1.0.0 --channel stable)"
check "leere Liste -> notFound (beta)"           "failure: notFound" "$(chrun --installed 1.0.0 --channel beta)"
check "Tag ohne Semver wird uebersprungen"       "latest=1.0.0 " "$(lst nightly:false:false v1.0.0:false:false; chrun --installed 0.9.0 --channel beta)"
echo '{"tag_name":"v1.2.0-beta.1","prerelease":true,"assets":[]}' > "$T/rel.json"
check "Einzelnes Prerelease im Stabil-Kanal -> notFound" "failure: notFound" "$(chrun --installed 1.0.0 --channel stable)"
check "Einzelnes Prerelease im Beta-Kanal" "result: newer latest=1.2.0-beta.1 " "$(chrun --installed 1.0.0 --channel beta)"
# Einstellungen der alten Bundle-ID (de.simongutjahr.ee4mac) werden uebernommen, wenn die neue Domain leer ist
LD=de.ee4mac-test.legacy$$
if ! defaults read launcher 2>/dev/null | grep -q "ee4mac\."; then
  mkdir -p "$T/mig"; export EE_MIGRATE_BASE="$T/mig"
  defaults write $LD ee4mac.lang de; defaults write $LD fremd 1
  out=$(EE4MAC_LEGACY_DOMAIN=$LD "$L" --migrate 2>&1); check "Defaults-Migration kopiert ee4mac.*-Schluessel" "defaults: 1" "$out"
  out=$(EE4MAC_LEGACY_DOMAIN=$LD "$L" --migrate 2>&1); check "Defaults-Migration ueberschreibt nichts (2. Lauf)" "defaults: 0" "$out"
  [ "$(defaults read launcher ee4mac.lang 2>/dev/null)" = de ] && echo "ok   Wert uebernommen" || { echo "FAIL Wert fehlt"; fail=1; }
  defaults delete launcher ee4mac.lang >/dev/null 2>&1; defaults delete $LD >/dev/null 2>&1
else echo "skip Defaults-Migration (Domain 'launcher' hat schon ee4mac.-Schluessel)"; fi
# HTTP: 404, 403, 500, Netzwerkfehler (nichts hoert zu)
cat > "$T/srv.py" <<'PY'
import http.server, sys
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(s):
        code = {"/404":404, "/403":403, "/500":500}.get(s.path, 200)
        body = b'{"tag_name":"v2.0.0","assets":[]}' if code == 200 else b'{}'
        if s.path == "/list": body = b'[{"tag_name":"v2.1.0-beta.1","prerelease":true,"assets":[]},{"tag_name":"v2.0.0","assets":[]}]'
        s.send_response(code); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)
    def log_message(*a): pass
http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), H).serve_forever()
PY
PORT=$((20000 + $$ % 20000)); python3 -I "$T/srv.py" $PORT & SRV=$!; sleep 1
# Auf CI-Runnern laufen die ersten URLSession-Anfragen gelegentlich in den Timeout: bis zu 3 Versuche, solange "timed out" kommt
try() { o=""; for _ in 1 2 3; do o=$(env "$@" 2>&1); case $o in *"timed out"*) ;; *) break ;; esac; done; printf '%s' "$o"; }
api() { try EE4MAC_UPDATE_API="http://127.0.0.1:$PORT$1" "$L" --check-update --installed 1.0.0; }
check "HTTP 200 (kein Asset)" "result: newer latest=2.0.0 installed=1.0.0 asset=-" "$(api /ok)"
check "HTTP-Liste, Kanal beta" "latest=2.1.0-beta.1" "$(try EE4MAC_UPDATE_API="http://127.0.0.1:$PORT/list" "$L" --check-update --installed 1.0.0 --channel beta)"
check "HTTP-Liste, Kanal stabil" "latest=2.0.0" "$(try EE4MAC_UPDATE_API="http://127.0.0.1:$PORT/list" "$L" --check-update --installed 1.0.0 --channel stable)"
check "HTTP 404 (noch kein Release)" "failure: notFound" "$(api /404)"
check "HTTP 403 (Limit)" "failure: rateLimit" "$(api /403)"
check "HTTP 500" "failure: http(500)" "$(api /500)"
check "Netzwerkfehler" "failure: network" "$(EE4MAC_UPDATE_API="http://127.0.0.1:9/x" "$L" --check-update --installed 1.0.0 2>&1)"
[ $fail = 0 ] && echo "update_test: alles ok" || echo "update_test: FEHLER"
exit $fail
