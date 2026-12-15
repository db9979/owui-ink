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
# Die OPENCODE_DISABLE_*-Schalter unten: keine Konfiguration aus der Arbeitskopie (der Agent könnte sich sonst
# per opencode.json selbst Rechte geben), keine Abrufe von opencode-Servern (Modellkatalog, Updates, Plugins).
LLM_KEY=""
if [ -n "${WERKSTATT_LLM_KEY_FILE:-}" ] && [ -r "$WERKSTATT_LLM_KEY_FILE" ]; then LLM_KEY=$(cat "$WERKSTATT_LLM_KEY_FILE"); fi
LLM_KEY=${LLM_KEY:-${WERKSTATT_LLM_KEY:-}}

runuser -u agent -- env -i HOME=/home/agent PATH="$PATH" LANG=C.UTF-8 \
  WERKSTATT_LLM_URL="${WERKSTATT_LLM_URL:?OpenWebUI-Adresse fehlt, z. B. http://open-webui:8080/api}" \
  WERKSTATT_LLM_KEY="$LLM_KEY" WERKSTATT_MODEL="${WERKSTATT_MODEL:?Modell-ID fehlt}" \
  OPENCODE_CONFIG=/opt/werkstatt/opencode.json EMSDK_DIR=/opt/emsdk \
  OPENCODE_DISABLE_PROJECT_CONFIG=1 OPENCODE_DISABLE_MODELS_FETCH=1 OPENCODE_DISABLE_AUTOUPDATE=1 \
  OPENCODE_DISABLE_LSP_DOWNLOAD=1 OPENCODE_DISABLE_DEFAULT_PLUGINS=1 OPENCODE_DISABLE_EXTERNAL_SKILLS=1 \
  OPENCODE_DISABLE_CLAUDE_CODE=1 \
  bash -c 'umask 002; cd "'"$D"'/work"; exec opencode serve --port 4096 --hostname 127.0.0.1 --pure' &
unset WERKSTATT_LLM_KEY LLM_KEY

exec runuser -u werkstatt -- env HOME=/home/werkstatt bash -c \
  'umask 002; git config --global --add safe.directory "*"; exec python3 -m uvicorn service:app --app-dir /opt/werkstatt --host 0.0.0.0 --port 8090'
