#!/usr/bin/env bash
# Startet opencode als Nutzer "agent" (ohne Geheimnisse) und den Werkstatt-Dienst als Nutzer "werkstatt".
set -euo pipefail
D=${WERKSTATT_DATA:-/data/werkstatt}
mkdir -p "$D/work" "$D/runs" "${WERKSTATT_VORSCHAU:-/data/vorschau}" "${WERKSTATT_FIRMWARE:-/data/firmware}"
chown werkstatt:werkstatt "$D" "$D/runs" "${WERKSTATT_VORSCHAU:-/data/vorschau}" "${WERKSTATT_FIRMWARE:-/data/firmware}"
chmod 0750 "$D"; chmod 0700 "$D/runs"
# Arbeitskopie: gehört dem Dienst, Gruppe "werk" darf schreiben (setgid, damit neue Dateien in der Gruppe bleiben).
# Ausnahme build/: die Build-Ordner des Agenten (quick-check.sh) bleiben seine – CMake setzt beim Kopieren
# Dateirechte, und das darf nur der Besitzer ("Operation not permitted" nach jedem Neustart).
W="$D/work"
find "$W" -path "$W/build" -prune -o -exec chown werkstatt:werk {} +
find "$W" -path "$W/build" -prune -o -exec chmod g+rwX {} +
find "$W" -path "$W/build" -prune -o -type d -exec chmod g+s {} +
if [ -d "$W/build" ]; then chown -R agent:werk "$W/build"; chmod -R g+rwX "$W/build"; fi
# Git verweigert sonst dem Agenten (anderer Nutzer als der Besitzer) "git log/diff/status" in der Arbeitskopie
git config --system --get-all safe.directory | grep -qx "$D/work" || git config --system --add safe.directory "$D/work"
# Der Agent darf in die Arbeitskopie, aber nicht in den Rest des Datenordners
setfacl -m u:agent:x "$D" 2>/dev/null || chmod o+x "$D"

# Geheimnisse dürfen für den Agenten nicht lesbar sein (Docker-Secrets behalten die Rechte der Datei auf dem Host)
for f in ${WERKSTATT_GIT_TOKEN_FILE:-} ${OTA_SIGNING_KEY_FILE:-}; do
  [ -n "$f" ] && [ -e "$f" ] || continue
  if runuser -u agent -- test -r "$f"; then
    echo "WARNUNG: $f ist für den Agenten lesbar. Auf dem Host: chown 1101 $f && chmod 400 $f" >&2
    export WERKSTATT_SECRET_WARNING=1
  fi
done

# Schlüssel des Agenten für die OpenWebUI: einziges Geheimnis, das der Agent sieht.
# Adresse, Modell und Schlüssel kommen aus dem Stack oder – vorrangig – aus dem Hub (llm.json, werkstatt/llm.py).
# Die OPENCODE_DISABLE_*-Schalter unten: keine Konfiguration aus der Arbeitskopie (der Agent könnte sich sonst
# per opencode.json selbst Rechte geben), keine Abrufe von opencode-Servern (Modellkatalog, Updates, Plugins).
# Ausgabe des Agenten: im Container-Log und in agent.log (zeigt der Hub, wenn der Agent nicht läuft)
AGENT_LOG="$D/agent.log"
start_agent() {
  local v=()
  if [ -f "$AGENT_LOG" ] && [ "$(stat -c %s "$AGENT_LOG")" -gt 1000000 ]; then
    tail -c 200000 "$AGENT_LOG" > "$AGENT_LOG.tmp" && mv "$AGENT_LOG.tmp" "$AGENT_LOG"
  fi
  touch "$AGENT_LOG"; chown werkstatt:werkstatt "$AGENT_LOG"; chmod 0640 "$AGENT_LOG"
  echo "--- $(date -Is) Agent startet" >> "$AGENT_LOG"
  mapfile -d '' -t v < <(WERKSTATT_DATA="$D" python3 /opt/werkstatt/llm.py)
  if [ -z "${v[0]:-}" ] || [ -z "${v[1]:-}" ]; then
    echo "WARNUNG: OpenWebUI-Adresse oder Modell fehlt – im Hub (Werkstatt → Modell-Verbindung) oder im Stack eintragen" >&2
  fi
  runuser -u agent -- env -i HOME=/home/agent PATH="$PATH" LANG=C.UTF-8 \
    WERKSTATT_LLM_URL="${v[0]:-http://unset.invalid/api}" WERKSTATT_LLM_KEY="${v[2]:-}" WERKSTATT_MODEL="${v[1]:-unset}" \
    OPENCODE_CONFIG=/opt/werkstatt/opencode.json EMSDK_DIR=/opt/emsdk \
    OPENCODE_DISABLE_PROJECT_CONFIG=1 OPENCODE_DISABLE_MODELS_FETCH=1 OPENCODE_DISABLE_AUTOUPDATE=1 \
    OPENCODE_DISABLE_LSP_DOWNLOAD=1 OPENCODE_DISABLE_DEFAULT_PLUGINS=1 OPENCODE_DISABLE_EXTERNAL_SKILLS=1 \
    OPENCODE_DISABLE_CLAUDE_CODE=1 \
    bash -c 'umask 002; cd "'"$D"'/work"; exec opencode serve --port 4096 --hostname 127.0.0.1 --pure' \
    > >(tee -a "$AGENT_LOG") 2> >(tee -a "$AGENT_LOG" >&2) &
  AGENT_PID=$!
  # Für den Dienst: ab jetzt antwortet nur noch der neue Agent (der alte ist beendet)
  date +%s > "$D/agent.started"; chown werkstatt:werkstatt "$D/agent.started"
}
# Wächter (root): Agent neu starten, wenn der Hub die Modell-Verbindung ändert oder der Agent abstürzt
(
  AGENT_PID=""; last=""
  while true; do
    sig=$(stat -c "%y %s" "$D/llm.json" 2>/dev/null || echo none)
    if [ "$sig" != "$last" ] || ! kill -0 "$AGENT_PID" 2>/dev/null; then
      if [ -n "$AGENT_PID" ] && kill -0 "$AGENT_PID" 2>/dev/null; then
        echo "Modell-Verbindung geändert – Agent startet neu" >&2
        kill "$AGENT_PID" 2>/dev/null; wait "$AGENT_PID" 2>/dev/null || true
        pkill -u agent -f "opencode serve" 2>/dev/null || true; sleep 1
      elif [ -n "$AGENT_PID" ]; then
        echo "Agent beendet – starte neu" >&2; sleep 3
      fi
      start_agent; last=$sig
    fi
    sleep 2
  done
) &

# Der Dienst prüft die Verbindung auch direkt (Verbindung testen) und braucht dafür den Schlüssel aus dem Stack;
# der Agent (anderer Nutzer) kann die Umgebung des Dienstes nicht lesen.
LLM_KEY=""
if [ -n "${WERKSTATT_LLM_KEY_FILE:-}" ] && [ -r "$WERKSTATT_LLM_KEY_FILE" ]; then LLM_KEY=$(cat "$WERKSTATT_LLM_KEY_FILE"); fi
export WERKSTATT_LLM_KEY="${LLM_KEY:-${WERKSTATT_LLM_KEY:-}}"
unset LLM_KEY WERKSTATT_LLM_KEY_FILE

exec runuser -u werkstatt -- env HOME=/home/werkstatt bash -c \
  'umask 002; git config --global --add safe.directory "*"; exec python3 -m uvicorn service:app --app-dir /opt/werkstatt --host 0.0.0.0 --port 8090'
