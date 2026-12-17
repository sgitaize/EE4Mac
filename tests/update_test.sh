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
rel v1.0.0-rc1 ""; check "1.0.0 > 1.0.0-rc1 (Release ist Vorabversion)" "result: ahead" "$(run --installed 1.0.0)"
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
# HTTP: 404, 403, 500, Netzwerkfehler (nichts hoert zu)
cat > "$T/srv.py" <<'PY'
import http.server, sys
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(s):
        code = {"/404":404, "/403":403, "/500":500}.get(s.path, 200)
        body = b'{"tag_name":"v2.0.0","assets":[]}' if code == 200 else b'{}'
        s.send_response(code); s.send_header("Content-Length", str(len(body))); s.end_headers(); s.wfile.write(body)
    def log_message(*a): pass
http.server.HTTPServer(("127.0.0.1", int(sys.argv[1])), H).serve_forever()
PY
PORT=$((20000 + $$ % 20000)); python3 -I "$T/srv.py" $PORT & SRV=$!; sleep 1
api() { EE4MAC_UPDATE_API="http://127.0.0.1:$PORT$1" "$L" --check-update --installed 1.0.0 2>&1; }
check "HTTP 200 (kein Asset)" "result: newer latest=2.0.0 installed=1.0.0 asset=-" "$(api /ok)"
check "HTTP 404 (noch kein Release)" "failure: notFound" "$(api /404)"
check "HTTP 403 (Limit)" "failure: rateLimit" "$(api /403)"
check "HTTP 500" "failure: http(500)" "$(api /500)"
check "Netzwerkfehler" "failure: network" "$(EE4MAC_UPDATE_API="http://127.0.0.1:9/x" "$L" --check-update --installed 1.0.0 2>&1)"
[ $fail = 0 ] && echo "update_test: alles ok" || echo "update_test: FEHLER"
exit $fail
