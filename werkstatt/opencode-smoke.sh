#!/usr/bin/env bash
# Rauchtest für opencode: startet „opencode serve“ so wie werkstatt/entrypoint.sh (gleiche Konfiguration und
# OPENCODE_DISABLE_*-Schalter, Modell-Adresse ist ein Platzhalter) und prüft die Schnittstellen, die
# werkstatt/service.py nutzt. Kein Modell nötig, kein Netz außer localhost.
#
#   werkstatt/opencode-smoke.sh [pfad/zu/opencode] [pfad/zu/opencode.json]
#
# Genutzt von der wöchentlichen opencode-Prüfung (.gitea/workflows/opencode-update.yml) und beim Bauen des
# Werkstatt-Images (CI). Exit 0 = alles da.
set -euo pipefail

OC="${1:-opencode}"
HERE="$(cd "$(dirname "$0")" && pwd)"
CFG="${2:-$HERE/opencode.json}"
[ -f "$CFG" ] || CFG=/opt/werkstatt/opencode.json
# freier Port: ein alter opencode auf festem Port würde sonst statt des neuen antworten
PORT="${SMOKE_PORT:-$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')}"
BASE="http://127.0.0.1:$PORT"
WORK="$(mktemp -d)"
HOMED="$(mktemp -d)"
LOG="$(mktemp)"
PID=""
EVPID=""

cleanup() {
  if [ -n "$EVPID" ]; then kill "$EVPID" 2>/dev/null || true; fi
  if [ -n "$PID" ]; then   # eigene Prozessgruppe (setsid): opencode samt Kindprozessen beenden
    kill -TERM -- "-$PID" 2>/dev/null || kill -TERM "$PID" 2>/dev/null || true
    for _ in 1 2 3 4 5 6 7 8 9 10; do kill -0 "$PID" 2>/dev/null || break; sleep 0.5; done
    kill -KILL -- "-$PID" 2>/dev/null || kill -KILL "$PID" 2>/dev/null || true
  fi
  rm -rf -- "$WORK" "$HOMED"
  rm -f -- "$LOG"
}
trap cleanup EXIT

# call METHODE PFAD [JSON]: gibt die Antwort aus; bei HTTP-Fehler mit Code und Text abbrechen
call() {
  local out code
  out="$(mktemp)"
  local body=()
  [ -n "${3:-}" ] && body=(-H 'Content-Type: application/json' --data "$3")
  code="$(curl -s --max-time "${SMOKE_TIMEOUT:-60}" -o "$out" -w '%{http_code}' -X "$1" "${body[@]}" "$BASE$2")" || code=000
  if [ "${code:0:1}" != 2 ]; then
    echo "FEHLER: $1 $2 → HTTP $code $(head -c 300 "$out")" >&2
    rm -f -- "$out"
    tail -n 40 "$LOG" >&2 || true
    exit 1
  fi
  cat "$out"
  rm -f -- "$out"
}

fail() {
  echo "FEHLER: $*" >&2
  echo "--- Ausgabe von opencode (Ende) ---" >&2
  tail -n 40 "$LOG" >&2 || true
  exit 1
}

echo "opencode $("$OC" --version 2>/dev/null || echo '?')"
git -C "$WORK" init -q 2>/dev/null || true
printf '# Rauchtest\n' > "$WORK/AGENTS.md"

cd "$WORK"
setsid env -i HOME="$HOMED" PATH="$PATH" LANG=C.UTF-8 \
    WERKSTATT_LLM_URL="http://127.0.0.1:9/api" WERKSTATT_LLM_KEY="" WERKSTATT_MODEL="smoke" \
    OPENCODE_CONFIG="$CFG" \
    OPENCODE_DISABLE_PROJECT_CONFIG=1 OPENCODE_DISABLE_MODELS_FETCH=1 OPENCODE_DISABLE_AUTOUPDATE=1 \
    OPENCODE_DISABLE_LSP_DOWNLOAD=1 OPENCODE_DISABLE_DEFAULT_PLUGINS=1 OPENCODE_DISABLE_EXTERNAL_SKILLS=1 \
    OPENCODE_DISABLE_CLAUDE_CODE=1 \
    "$OC" serve --port "$PORT" --hostname 127.0.0.1 --pure > "$LOG" 2>&1 &
PID=$!
disown "$PID" 2>/dev/null || true   # keine „Killed“-Meldung beim Aufräumen
cd - > /dev/null

# 1. Gesundheit (wie _agent_ok im Dienst)
for _ in $(seq 1 60); do
  kill -0 "$PID" 2>/dev/null || fail "opencode hat sich beendet"
  if curl -fs --max-time 3 -o /dev/null "$BASE/global/health"; then break; fi
  sleep 1
done
curl -fs --max-time 5 -o /dev/null "$BASE/global/health" || fail "GET /global/health antwortet nicht in 60 s"
echo "ok   GET /global/health"

# 2. Ereignisstrom (wie _EventBus im Dienst): offen halten – trennt ein Client /event, hält opencode
#    rund 45 s an. Am Ende muss er etwas geliefert haben.
curl -s -N "$BASE/event?directory=$WORK" > "$HOMED/events" 2>/dev/null &
EVPID=$!
disown "$EVPID" 2>/dev/null || true

# 3. Sitzung anlegen, lesen, abbrechen, löschen – wie _oc im Dienst immer mit ?directory=
Q="directory=$WORK"
SID="$(call POST "/session?$Q" '{"title":"Rauchtest"}' | python3 -c 'import json,sys; print(json.load(sys.stdin)["id"])')"
[ -n "$SID" ] || fail "POST /session liefert keine id"
echo "ok   POST /session ($SID)"
call GET "/session/$SID?$Q" > /dev/null
echo "ok   GET /session/{id}"
call POST "/session/$SID/abort?$Q" > /dev/null
echo "ok   POST /session/{id}/abort"
call DELETE "/session/$SID?$Q" > /dev/null
echo "ok   DELETE /session/{id}"

sleep 1
[ -s "$HOMED/events" ] || fail "GET /event liefert nichts"
echo "ok   GET /event"
call GET /global/health > /dev/null
echo "ok   GET /global/health (danach)"

echo "Rauchtest bestanden"
