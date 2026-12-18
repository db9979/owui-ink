#!/usr/bin/env bash
# Vollständige Prüfung einer Arbeitskopie. Der Werkstatt-Dienst nimmt dieses Skript immer vom Stand `main`.
#   werkstatt/check.sh <arbeitskopie> <ausgabe-ordner>
# Gibt je Stufe eine JSON-Zeile aus: {"stage":"ctest","ok":true,"secs":12,"log":"…letzte Zeilen…"}
# Stufen wählbar über WERKSTATT_STAGES (Standard: ctest,hub,sim,wasm,e2e,idf); bricht nach dem ersten Fehler ab.
set -uo pipefail
SRC=$(cd "$1" && pwd); OUT=$(mkdir -p "$2" && cd "$2" && pwd)
B=${WERKSTATT_BUILD:-$OUT/build}; mkdir -p "$B"
STAGES=${WERKSTATT_STAGES:-ctest,hub,sim,wasm,e2e,idf}
J=$(nproc)
# LVGL aus dem Werkstatt-Image nehmen, wenn die Version passt (kein Download nötig)
LV=()
lv_want=$(sed -n 's/.*OWUI_LVGL_VERSION "\([^"]*\)".*/\1/p' "$SRC/firmware/cmake/lvgl.cmake" 2>/dev/null)
if [ -n "$lv_want" ] && [ "$(cat /opt/lvgl/.owui-version 2>/dev/null)" = "$lv_want" ]; then
  LV=(-DFETCHCONTENT_SOURCE_DIR_OWUI_LVGL=/opt/lvgl)
fi

st_ctest() { cmake -S host -B "$B/host" "${LV[@]}" && cmake --build "$B/host" -j"$J" && ctest --test-dir "$B/host" --output-on-failure; }
st_hub()   { (cd hub && python3 -m unittest discover -s tests); }
st_sim()   { cmake -S host -B "$B/host" "${LV[@]}" >/dev/null && cmake --build "$B/host" -j"$J" --target owui_sim && mkdir -p "$OUT/shots" "$OUT/shots_en" && "$B/host/owui_sim" "$OUT/shots" && OWUI_SIM_LANG_EN=1 "$B/host/owui_sim" "$OUT/shots_en"; }
st_wasm()  {
  ( [ -n "${EMSDK:-}" ] || . "${EMSDK_DIR:-/opt/emsdk}/emsdk_env.sh" >/dev/null 2>&1
    emcmake cmake -S web/device -B "$B/wasm" -DCMAKE_BUILD_TYPE=Release "${LV[@]}" && cmake --build "$B/wasm" -j"$J" ) &&
  rm -rf "$OUT/wasm" && cp -r "$B/wasm/dist" "$OUT/wasm"
}
st_e2e()   {
  local mp=${WERKSTATT_MOCK_PORT:-9200} hp=${WERKSTATT_HUB_PORT:-8810} rc
  local wp=${WERKSTATT_MOCK_WS_PORT:-8091}
  python3 tools/mock_owui/mock_owui.py --port "$mp" > "$OUT/mock.log" 2>&1 & local mpid=$!
  python3 tools/mock_werkstatt.py --port "$wp" > "$OUT/mock_werkstatt.log" 2>&1 & local wpid=$!
  (cd hub && OWUI_INK_DATA_DIR="$OUT/hubdata" OWUI_URL="http://127.0.0.1:$mp" OWUI_API_KEY=ci \
     OWUI_INK_DEVICE_DIR="$OUT/wasm" OWUI_INK_VORSCHAU_DIR="$OUT/wasm" WERKSTATT_URL="http://127.0.0.1:$wp" \
     python3 -m uvicorn app.main:app --port "$hp" > "$OUT/hub.log" 2>&1) & local hpid=$!
  for _ in $(seq 1 30); do curl -fs "localhost:$hp/health" >/dev/null && break; sleep 1; done
  MOCK_OWUI_URL="http://127.0.0.1:$mp" node web/device/tests/e2e.cjs "http://127.0.0.1:$hp/device/" "$OUT/e2e"; rc=$?
  kill $mpid $wpid $hpid 2>/dev/null; wait $mpid $wpid $hpid 2>/dev/null
  return $rc
}
st_idf()   {
  ( . "${IDF_PATH:-/opt/esp/idf}/export.sh" >/dev/null 2>&1
    cd firmware && idf.py -B "$B/idf" set-target esp32s31 && idf.py -B "$B/idf" build ) &&
  mkdir -p "$OUT/firmware" && cp "$B/idf/owui-ink.bin" "$OUT/firmware/"
}

cd "$SRC" || exit 2
rc=0
IFS=, read -ra list <<< "$STAGES"
for s in "${list[@]}"; do
  t0=$(date +%s)
  if "st_$s" > "$OUT/$s.log" 2>&1; then ok=true; else ok=false; rc=1; fi
  python3 - "$s" "$ok" "$(( $(date +%s) - t0 ))" "$OUT/$s.log" <<'PY'
import json, sys
s, ok, secs, log = sys.argv[1:]
tail = open(log, encoding="utf-8", errors="replace").read()[-1500:]
print(json.dumps({"stage": s, "ok": ok == "true", "secs": int(secs), "log": tail}, ensure_ascii=False), flush=True)
PY
  [ $rc -eq 0 ] || break
done
exit $rc
