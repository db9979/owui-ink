#!/usr/bin/env bash
# Schnelle Prüfung für den Agenten. Läuft in der Arbeitskopie.
#   werkstatt/quick-check.sh        Kern bauen und testen (ctest)
#   werkstatt/quick-check.sh hub    Hub-Tests (Python, hub/tests)
#   werkstatt/quick-check.sh alle   beides
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
WHAT=${1:-kern}

kern() {
  local B=${WERKSTATT_QUICK_BUILD:-build/quick}
  cmake -S host -B "$B" -DCMAKE_BUILD_TYPE=Debug >/dev/null
  cmake --build "$B" -j"$(nproc)" 2>&1 | grep -E "error|warning: unused|Error" | head -40 || true
  cmake --build "$B" -j"$(nproc)" >/dev/null
  ctest --test-dir "$B" --output-on-failure 2>&1 | tail -30
}

hub() {
  # Ausgabe gekürzt: bei Erfolg nur die Zusammenfassung, bei Fehlern die letzten Zeilen mit den Fehlern.
  local out rc=0
  out=$(cd hub && python3 -m unittest discover -s tests 2>&1) || rc=$?
  printf '%s\n' "$out" | tail -40
  return "$rc"
}

case "$WHAT" in
  kern) kern ;;
  hub)  hub ;;
  alle) kern; hub ;;
  *) echo "Unbekannt: $WHAT (kern, hub oder alle)" >&2; exit 2 ;;
esac
