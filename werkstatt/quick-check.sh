#!/usr/bin/env bash
# Schnelle Prüfung für den Agenten: Kern bauen und testen (ctest). Läuft in der Arbeitskopie.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
B=${WERKSTATT_QUICK_BUILD:-build/quick}
cmake -S host -B "$B" -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$B" -j"$(nproc)" 2>&1 | grep -E "error|warning: unused|Error" | head -40 || true
cmake --build "$B" -j"$(nproc)" >/dev/null
ctest --test-dir "$B" --output-on-failure 2>&1 | tail -30
