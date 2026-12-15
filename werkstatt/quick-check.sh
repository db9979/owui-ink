#!/usr/bin/env bash
# Schnelle Prüfung für den Agenten. Läuft in der Arbeitskopie.
#   werkstatt/quick-check.sh        Kern bauen und testen (ctest)
#   werkstatt/quick-check.sh hub    Hub-Tests (Python, hub/tests)
#   werkstatt/quick-check.sh wasm   virtuelles Gerät (WebAssembly) bauen, wie die Prüfung „wasm“
#   werkstatt/quick-check.sh alle   Kern und Hub
#   werkstatt/quick-check.sh neu    Kern-Build verwerfen und neu bauen (bei kaputtem Build-Ordner)
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
WHAT=${1:-kern}

B=${WERKSTATT_QUICK_BUILD:-build/quick}

kern() {
  local extra=()
  # LVGL aus dem Image nehmen, wenn die Version zu firmware/cmake/lvgl.cmake passt (spart Netz und Zeit).
  local want; want=$(sed -n 's/.*OWUI_LVGL_VERSION "\([^"]*\)".*/\1/p' firmware/cmake/lvgl.cmake)
  if [ -n "$want" ] && [ "$(cat /opt/lvgl/.owui-version 2>/dev/null)" = "$want" ]; then
    extra+=(-DFETCHCONTENT_SOURCE_DIR_OWUI_LVGL=/opt/lvgl)
  fi
  mkdir -p "$(dirname "$B")"
  if ! cmake -S host -B "$B" -DCMAKE_BUILD_TYPE=Debug "${extra[@]}" > "$B.cmake.log" 2>&1; then
    if [ -d "$B" ]; then
      # Alter Build-Ordner unbrauchbar (Rechte, Cache von anderem Stand): einmal frisch anlegen
      echo "Build-Ordner $B war unbrauchbar und wird neu angelegt."
      rm -rf "$B"
      cmake -S host -B "$B" -DCMAKE_BUILD_TYPE=Debug "${extra[@]}" > "$B.cmake.log" 2>&1 || {
        tail -30 "$B.cmake.log"
        echo "CMake-Konfiguration scheitert auch mit frischem Build-Ordner. Liegt das nicht an deiner Änderung: als Umgebungsfehler melden und aufhören." >&2
        return 1; }
    else
      tail -30 "$B.cmake.log"
      echo "CMake-Konfiguration fehlgeschlagen. Liegt das nicht an deiner Änderung: als Umgebungsfehler melden und aufhören." >&2
      return 1
    fi
  fi
  cmake --build "$B" -j"$(nproc)" 2>&1 | grep -E "error|warning: unused|Error" | head -40 || true
  cmake --build "$B" -j"$(nproc)" >/dev/null
  ctest --test-dir "$B" --output-on-failure 2>&1 | tail -30
}

wasm() {
  local W=${WERKSTATT_QUICK_WASM:-build/quick-wasm} extra=()
  local want; want=$(sed -n 's/.*OWUI_LVGL_VERSION "\([^"]*\)".*/\1/p' firmware/cmake/lvgl.cmake)
  if [ -n "$want" ] && [ "$(cat /opt/lvgl/.owui-version 2>/dev/null)" = "$want" ]; then
    extra+=(-DFETCHCONTENT_SOURCE_DIR_OWUI_LVGL=/opt/lvgl)
  fi
  [ -n "${EMSDK:-}" ] || . "${EMSDK_DIR:-/opt/emsdk}/emsdk_env.sh" >/dev/null 2>&1
  if [ -d "$W" ] && ! emcmake cmake -S web/device -B "$W" -DCMAKE_BUILD_TYPE=Release "${extra[@]}" >/dev/null 2>&1; then
    echo "Build-Ordner $W war unbrauchbar und wird neu angelegt."
    rm -rf "$W"
  fi
  { emcmake cmake -S web/device -B "$W" -DCMAKE_BUILD_TYPE=Release "${extra[@]}" && cmake --build "$W" -j"$(nproc)"; } 2>&1 | tail -30
  return "${PIPESTATUS[0]}"
}

hub() {
  # Ausgabe gekürzt: bei Erfolg nur die Zusammenfassung, bei Fehlern die letzten Zeilen mit den Fehlern.
  local out rc=0
  out=$(cd hub && python3 -m unittest discover -s tests 2>&1) || rc=$?
  printf '%s\n' "$out" | tail -40
  return "$rc"
}

mkdir -p "$(dirname "$B")"
case "$WHAT" in
  kern) kern ;;
  neu)  rm -rf "$B" "$B.cmake.log"; kern ;;
  hub)  hub ;;
  wasm) wasm ;;
  alle) kern; hub ;;
  *) echo "Unbekannt: $WHAT (kern, hub, wasm, alle oder neu)" >&2; exit 2 ;;
esac
