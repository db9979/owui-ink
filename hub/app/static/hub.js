// OWUI Ink Hub – Oberfläche: Navigation, Bereiche, Aufrufe an die Hub-API (unverändert, siehe hub/app/main.py)
'use strict';
const $ = (id) => document.getElementById(id);

// ---------------------------------------------------------------- Hilfen
// Element bauen: h('div', {class: 'x', onclick: fn}, 'Text', kind, …) – Texte immer als Text, nie als HTML
function h(tag, attrs, ...kids) {
  const el = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs || {})) {
    if (v == null || v === false) continue;
    if (k.startsWith('on')) el.addEventListener(k.slice(2), v);
    else if (k === 'class') el.className = v;
    else if (k === 'text') el.textContent = v;
    else if (k === 'value') el.value = v;   // Textfelder kennen value nur als Eigenschaft
    else if (k in el && typeof v !== 'string') el[k] = v;
    else el.setAttribute(k, v === true ? '' : v);
  }
  for (const c of kids.flat()) if (c != null && c !== false) el.append(c);
  return el;
}
let ME = null;   // /api/me: Konto und Rolle (null = Hub ohne Konten)
async function api(path, opt = {}) {
  const headers = {'X-OWUI-Ink': '1', ...(opt.headers || {})};
  let body = opt.body;
  if (body && typeof body === 'object' && !(body instanceof Blob)) { body = JSON.stringify(body); headers['Content-Type'] = 'application/json'; }
  const r = await fetch(path, {method: opt.method || 'GET', headers, body, cache: 'no-store'});
  const type = r.headers.get('content-type') || '';
  const data = type.includes('json') ? await r.json().catch(() => ({})) : await r.text();
  if (r.status === 401 && ME && ME.accounts && !path.startsWith('/api/auth/')) showLogin();   // Sitzung abgelaufen
  if (!r.ok) throw Object.assign(new Error((data && data.detail) || `Fehler ${r.status}`), {status: r.status, data});
  return data;
}
function toast(msg, err) {
  const t = h('div', {class: 'toast' + (err ? ' err' : ''), role: err ? 'alert' : 'status', text: msg});
  $('toasts').append(t);
  setTimeout(() => t.remove(), err ? 7000 : 4000);
}
// Dialog statt confirm()/prompt(): ask({title, text, ok, danger, input}) → true/Text oder false
// line: einzeilige Eingabe {placeholder, value, list} – liefert den Text (auch leer) oder false bei Abbruch
function ask({title, text = '', ok = 'OK', danger = false, input = null, line = null, choose = null}) {
  const d = $('dlg');
  $('dlg-t').textContent = title; $('dlg-p').textContent = text;
  $('dlg-ok').textContent = ok; $('dlg-ok').className = 'btn primary' + (danger ? ' danger' : '');
  const inp = $('dlg-in'); inp.hidden = input == null; inp.value = ''; inp.placeholder = input || '';
  const ln = $('dlg-line'); ln.hidden = !line; ln.value = (line && line.value) || ''; ln.placeholder = (line && line.placeholder) || '';
  $('dlg-list').replaceChildren(...((line && line.list) || []).map((v) => h('option', {value: v})));
  const sel = $('dlg-sel'); sel.hidden = !choose;   // Auswahl aus einer Liste: [{value, label}]
  sel.replaceChildren(...(choose || []).map((o) => new Option(o.label, o.value)));
  return new Promise((res) => {
    d.onclose = () => res(d.returnValue !== 'ok' ? false : choose ? sel.value : line ? ln.value.trim() : input == null ? true : inp.value.trim() || false);
    d.returnValue = ''; d.showModal(); (choose ? sel : line ? ln : input == null ? $('dlg-ok') : inp).focus();
    if (line) ln.select();
  });
}
function ago(t) {
  const s = Math.max(0, Math.round(Date.now() / 1000 - t));
  if (s < 90) return 'gerade eben';
  if (s < 5400) return 'vor ' + Math.round(s / 60) + ' min';
  if (s < 36 * 3600) return 'vor ' + Math.round(s / 3600) + ' h';
  return new Date(t * 1000).toLocaleString('de-DE', {dateStyle: 'medium', timeStyle: 'short'});
}
function setPill(el, kind, text) { el.className = 'pill' + (kind ? ' ' + kind : ''); el.textContent = text; }
const ms = (v) => v == null ? '–' : v < 1000 ? v + ' ms' : (v / 1000).toFixed(1).replace('.', ',') + ' s';

// ---------------------------------------------------------------- Navigation (Hash: #bereich oder #bereich/reiter)
const SECTIONS = ['uebersicht', 'geraet', 'inhalte', 'konto', 'werkstatt', 'konten', 'einrichtung', 'system'];
const loaders = {};      // Bereich → Ladefunktion (beim ersten Öffnen und bei Rückkehr)
let current = null;
function route() {
  let [s, tab] = location.hash.slice(1).split('/');
  if (!SECTIONS.includes(s) || document.querySelector(`#nav a[data-s="${s}"]`).hidden) s = 'uebersicht';
  for (const id of SECTIONS) $('s-' + id).hidden = id !== s;
  $('main').classList.toggle('wide', s === 'werkstatt');
  for (const a of document.querySelectorAll('#nav a')) {
    if (a.dataset.s === s) a.setAttribute('aria-current', 'page'); else a.removeAttribute('aria-current');
  }
  const tabs = document.querySelector(`[data-tabs="${s}"]`);
  if (tabs) showTab(tabs, tab || tabs.dataset.cur || tabs.querySelector('button').dataset.t);
  if (current !== s) { current = s; window.scrollTo(0, 0); }
  if (loaders[s]) loaders[s]();
}
function showTab(tabs, t) {
  const sec = tabs.closest('section');
  if (!sec.querySelector(`[data-tab="${t}"]`)) t = tabs.querySelector('button').dataset.t;
  tabs.dataset.cur = t;
  for (const b of tabs.querySelectorAll('button')) b.setAttribute('aria-selected', b.dataset.t === t);
  for (const p of sec.querySelectorAll('[data-tab]')) p.hidden = p.dataset.tab !== t;
  if (loaders[sec.id.slice(2) + '/' + t]) loaders[sec.id.slice(2) + '/' + t]();
}
for (const tabs of document.querySelectorAll('[data-tabs]'))
  tabs.addEventListener('click', (e) => {
    const b = e.target.closest('button'); if (!b) return;
    history.replaceState(null, '', '#' + tabs.dataset.tabs + '/' + b.dataset.t); showTab(tabs, b.dataset.t);
  });
window.addEventListener('hashchange', route);

// ---------------------------------------------------------------- Hub-Version und Update
let upd = null;
async function check() {
  if (ME && !ME.admin) return;   // Updates nur für Admins
  $('ustate').textContent = 'Suche nach Updates …'; $('btn').disabled = true; $('umsg').hidden = true;
  setPill($('o-hub-pill'), 'busy', 'prüft');
  try {
    upd = await api('/api/update/check');
    $('cur').textContent = upd.current; $('hubver').textContent = 'Hub ' + upd.current; $('o-hub').textContent = 'Version ' + upd.current;
    $('usrc').textContent = 'Update-Quelle: ' + (upd.source || '?') + (upd.source_default
      ? ' (Standard – OWUI_INK_UPDATE_REPO ist im Hub-Container nicht gesetzt)' : ' · ' + (upd.source_url || ''));
    const acc = upd.accounts || {};
    $('uacc').textContent = 'Konten: ' + (acc.on ? 'an' : acc.env == null
      ? 'aus – OWUI_INK_ACCOUNTS kommt im Hub-Container nicht an (fehlt im Compose unter environment:)'
      : acc.env === '' ? 'aus – OWUI_INK_ACCOUNTS ist im Container leer' : 'aus – OWUI_INK_ACCOUNTS hat den Wert „' + acc.env + '“, erwartet wird on');
    if (upd.error) { $('ustate').textContent = upd.error; setPill($('o-hub-pill'), 'warn', 'unbekannt'); $('o-hub-sub').textContent = upd.error; return; }
    if (upd.ahead) {
      $('ustate').textContent = 'Neuer als die Update-Quelle – dort ist ' + upd.latest + ' die neueste (' + upd.source + '). Die Quelle hängt hinterher oder ist die falsche.';
      setPill($('o-hub-pill'), 'warn', 'prüfen'); $('o-hub-sub').textContent = 'Update-Quelle hängt hinterher.'; return;
    }
    if (!upd.update_available) {
      $('ustate').textContent = 'Aktuell – neueste Version ist ' + upd.latest + (upd.source ? ' (laut ' + upd.source + ')' : '') + '.';
      setPill($('o-hub-pill'), 'ok', 'aktuell'); $('o-hub-sub').textContent = 'Neueste Version ist installiert.'; return;
    }
    $('ustate').textContent = 'Version ' + upd.latest + ' ist verfügbar' + (upd.source ? ' (' + upd.source + ')' : '') + '.';
    setPill($('o-hub-pill'), 'warn', 'Update'); $('o-hub-sub').textContent = 'Version ' + upd.latest + ' ist verfügbar.';
    if (upd.can_apply) $('btn').disabled = false;
    else { $('umsg').hidden = false; $('umsg').textContent = 'Für Updates per Klick im Stack PORTAINER_URL und PORTAINER_API_TOKEN setzen (Portainer → My account → Access tokens, siehe docs/portainer.md). Sonst in Portainer „Pull and redeploy“.'; }
  } catch (e) { $('ustate').textContent = 'Update-Prüfung fehlgeschlagen.'; setPill($('o-hub-pill'), 'err', 'Fehler'); }
  finally { if (window.__dstatusAgain) window.__dstatusAgain(); }  // Firmware-Warnung braucht die neueste Version
}
$('recheck').onclick = check;
const fmtAt = (at) => new Date(at * 1000).toLocaleString('de-DE', {dateStyle: 'short', timeStyle: 'short'});
async function autoload() {
  if (ME && !ME.admin) return;
  try {
    const a = await api('/api/update/auto');
    $('uauto').checked = a.enabled; $('uauto').disabled = a.locked || !a.configured;
    const parts = [`zwischen ${a.hours[0]} und ${a.hours[1]} Uhr, nur wenn die Werkstatt nichts bearbeitet`];
    if (a.locked) parts[0] = 'im Stack abgeschaltet (OWUI_INK_AUTO_UPDATE=0)';
    else if (!a.configured) parts[0] = 'braucht PORTAINER_URL und PORTAINER_API_TOKEN';
    if (a.pending_to) parts.push(`Update auf ${a.pending_to} läuft`);
    if (a.last_applied) parts.push(`zuletzt ${fmtAt(a.last_applied.at)}: ${a.last_applied.from} → ${a.last_applied.to}`);
    if (a.last_error) parts.push(a.last_error);
    else if (a.last_check && a.enabled) parts.push(`letzte Prüfung ${fmtAt(a.last_check.at)}: ${a.last_check.result}`);
    $('uautoinfo').textContent = parts.join(' · ');
  } catch (e) { $('uautoinfo').textContent = ''; }
}
$('uauto').onchange = async () => {
  try { await api('/api/update/auto', {method: 'PUT', body: {enabled: $('uauto').checked}});
    toast($('uauto').checked ? 'Nächtliches Update an.' : 'Nächtliches Update aus.'); }
  catch (e) { toast(e.message, true); }
  autoload();
};
$('btn').onclick = async () => {
  if (!await ask({title: 'Hub aktualisieren?', text: 'Portainer lädt das neue Image und startet den Hub neu. Das dauert etwa eine Minute; die Seite lädt danach von selbst neu.', ok: 'Aktualisieren'})) return;
  $('btn').disabled = true;
  try {
    const d = await api('/api/update/apply', {method: 'POST'});
    toast(d.message || 'Update gestartet.');
    $('ustate').textContent = 'Update läuft – die Seite lädt danach automatisch neu.';
    const t0 = Date.now();
    const wait = setInterval(async () => {
      try { const hl = await (await fetch('/health', {cache: 'no-store'})).json();
        if (Date.now() - t0 > 15000 && hl.status === 'ok') { clearInterval(wait); location.reload(); } } catch (e) { /* Hub startet neu */ }
    }, 3000);
  } catch (e) { toast(e.message || 'Update fehlgeschlagen.', true); $('btn').disabled = false; }
};

// ---------------------------------------------------------------- Gerät: Bericht, Einstellungen, Wörter
const DKEYS = ['light', 'warmth', 'volume', 'font', 'light_off_s', 'sleep_min', 'dock_light', 'inbox', 'deep_standby', 'inbox_min', 'start_recent', 'start_tiles', 'tz'];
const tileBoxes = () => [...document.querySelectorAll('#s_start_tiles input[data-bit]')];
let report = null, words = [], dsaved = null;
function dread() {
  const v = {};
  for (const k of DKEYS) {
    if (k === 'font') { v.font = Number($('s_font').dataset.v || 1); continue; }
    if (k === 'tz') { v.tz = $('s_tz').value; continue; }
    if (k === 'start_tiles') { v.start_tiles = tileBoxes().reduce((n, b) => n | (b.checked ? Number(b.dataset.bit) : 0), 0); continue; }
    const el = $('s_' + k); v[k] = el.type === 'checkbox' ? el.checked : Number(el.value);
  }
  if ($('s_model').value) v.model = $('s_model').value;
  return v;
}
function dshow(st) {
  for (const k of DKEYS) {
    if (st[k] === undefined) continue;
    if (k === 'font') { setFont(st.font); continue; }
    if (k === 'tz') {
      const sel = $('s_tz');
      if (![...sel.options].some((o) => o.value === st.tz)) sel.append(new Option(st.tz, st.tz));
      sel.value = st.tz; continue;
    }
    if (k === 'start_tiles') { for (const b of tileBoxes()) b.checked = (st.start_tiles & Number(b.dataset.bit)) !== 0; continue; }
    const el = $('s_' + k); if (el.type === 'checkbox') el.checked = st[k]; else el.value = st[k];
  }
  if (st.model) {
    const sel = $('s_model');
    if (![...sel.options].some((o) => o.value === st.model)) sel.append(new Option(st.model, st.model));
    sel.value = st.model;
  }
  dvalues(); dsaved = JSON.stringify(dread()); ddirty();
}
function setFont(v) {
  $('s_font').dataset.v = v;
  for (const b of $('s_font').querySelectorAll('button')) { b.classList.toggle('on', Number(b.dataset.v) === Number(v)); b.setAttribute('aria-checked', Number(b.dataset.v) === Number(v)); }
}
function dvalues() { for (const k of ['light', 'warmth', 'volume']) $('v_' + k).textContent = $('s_' + k).value + ' %'; }
function ddirty() {
  const dirty = dsaved !== null && JSON.stringify(dread()) !== dsaved;
  $('dsave').disabled = !dirty; $('dbar').classList.toggle('dirty', dirty);
  $('dstate').textContent = dirty ? 'Geänderte Werte – noch nicht gesendet' : 'Keine Änderungen';
}
$('s_font').onclick = (e) => { const b = e.target.closest('button'); if (b) { setFont(b.dataset.v); ddirty(); } };
for (const b of tileBoxes()) b.addEventListener('change', ddirty);
for (const k of ['light', 'warmth', 'volume', 'light_off_s', 'sleep_min', 'dock_light', 'inbox', 'deep_standby', 'inbox_min', 'start_recent', 'model'])
  $('s_' + k).addEventListener(k === 'light' || k === 'warmth' || k === 'volume' ? 'input' : 'change', () => { dvalues(); ddirty(); });
$('dsave').onclick = async () => {
  $('dsave').disabled = true;
  try {
    await api(dq('/api/device/settings'), {method: 'PUT', body: dread()});
    dsaved = JSON.stringify(dread()); ddirty(); toast('Gesendet. Das Gerät übernimmt die Werte beim nächsten Abgleich.');
  } catch (e) { toast(e.message || 'Senden fehlgeschlagen.', true); ddirty(); }
};
async function mload() {   // Standard-Assistent: Modelle der OpenWebUI über den Geräte-Proxy des Hubs
  try {
    const list = ((await api('/api/device/owui/api/models')).data || []).filter((m) => !(m.info && m.info.meta && m.info.meta.hidden) && m.owned_by !== 'arena');
    const asst = (m) => !!(m.preset || (m.info && m.info.base_model_id));
    list.sort((a, b) => (asst(b) - asst(a)) || (a.name || a.id).localeCompare(b.name || b.id, 'de'));
    const sel = $('s_model'), keep = sel.value;
    for (const m of list) if (![...sel.options].some((o) => o.value === m.id)) sel.append(new Option(m.name || m.id, m.id));
    sel.value = keep;
  } catch (e) { /* ohne Modellliste bleibt nur „wie am Gerät gewählt“ */ }
}
let devId = '';   // gewähltes Gerät ('' = erstes/virtuelles)
const dq = (p) => devId ? p + (p.includes('?') ? '&' : '?') + 'device=' + devId : p;
async function devlist() {
  try {
    const list = (await api('/api/devices')).devices || [];
    const sel = $('devsel'); sel.textContent = '';
    for (const d of list) sel.append(new Option(d.name || d.id || 'Gerät', d.id));
    sel.value = list.some((d) => d.id === devId) ? devId : (devId = '');
    $('devselw').hidden = list.length < 2;
  } catch (e) { $('devselw').hidden = true; }
}
$('devsel').onchange = () => { devId = $('devsel').value; dsaved = null; $('dbar').classList.remove('dirty'); rload(); };
$('dshot').onclick = async () => {
  try { await api(dq('/api/device/snapshot/request'), {method: 'POST'}); toast('Angefordert. Das Bild kommt beim nächsten Abgleich.'); rload(); }
  catch (e) { toast(e.message || 'Anfordern fehlgeschlagen.', true); }
};
function sparkline(points) {   // Akku in %, eine Linie, Tooltip beim Überfahren
  const box = $('dbat'); box.textContent = '';
  if (points.length < 2) { box.append(h('div', {class: 'empty', text: 'Noch zu wenige Messwerte.'})); return; }
  const W = 320, H = 90, P = 4, t0 = points[0][0], t1 = points[points.length - 1][0] || t0 + 1;
  const X = (t) => P + (W - 2 * P) * (t - t0) / Math.max(1, t1 - t0), Y = (v) => P + (H - 2 * P) * (1 - v / 100);
  const ns = 'http://www.w3.org/2000/svg', el = (n, a) => { const e = document.createElementNS(ns, n); for (const k in a) e.setAttribute(k, a[k]); return e; };
  const svg = el('svg', {viewBox: `0 0 ${W} ${H}`, width: '100%', role: 'img', 'aria-label': 'Akkuverlauf'});
  for (const v of [0, 50, 100]) svg.append(el('line', {x1: P, x2: W - P, y1: Y(v), y2: Y(v), stroke: 'currentColor', 'stroke-opacity': '.12', 'stroke-width': 1}));
  for (let i = 0; i < points.length - 1; i++)   // Ladephasen hinterlegt
    if (points[i][2]) svg.append(el('rect', {class: 'charge', x: X(points[i][0]), y: P, width: Math.max(1, X(points[i + 1][0]) - X(points[i][0])), height: H - 2 * P, fill: 'var(--accent,#2563eb)', 'fill-opacity': '.10'}));
  svg.append(el('polyline', {points: points.map(([t, v]) => X(t).toFixed(1) + ',' + Y(v).toFixed(1)).join(' '), fill: 'none',
    stroke: 'var(--accent,#2563eb)', 'stroke-width': 2, 'stroke-linejoin': 'round', 'stroke-linecap': 'round'}));
  const dot = el('circle', {r: 4, fill: 'var(--accent,#2563eb)', stroke: 'var(--card,#fff)', 'stroke-width': 2, visibility: 'hidden'});
  const tip = h('div', {class: 'sub', style: 'min-height:1.4em'});
  svg.append(dot);
  svg.addEventListener('pointermove', (e) => {
    const r = svg.getBoundingClientRect(), t = t0 + (t1 - t0) * ((e.clientX - r.left) / r.width * W - P) / (W - 2 * P);
    let best = points[0]; for (const p of points) if (Math.abs(p[0] - t) < Math.abs(best[0] - t)) best = p;
    dot.setAttribute('cx', X(best[0])); dot.setAttribute('cy', Y(best[1])); dot.setAttribute('visibility', 'visible');
    tip.textContent = best[1] + ' % · ' + new Date(best[0] * 1000).toLocaleString('de-DE', {weekday: 'short', hour: '2-digit', minute: '2-digit'}) + (best[2] ? ' · lädt' : '') +
      (best.length > 3 && !best[2] && best[3] < 0 ? ' · ' + (-best[3]) + ' mA' : '') + (best[4] ? ' · ' + (POWER[best[4]] || best[4]) : '');
  });
  svg.addEventListener('pointerleave', () => { dot.setAttribute('visibility', 'hidden'); tip.textContent = ''; });
  box.append(svg, tip);
}
const POWER = {active: 'in Bedienung', idle: 'Licht aus, in Ruhe', standby: 'Standby'};
function usage(b) {   // Verbrauch je Zustand (24 h) und geschätzte Restlaufzeit
  const box = $('dusage-rows'); box.textContent = '';
  const u = b.usage || {};
  for (const k of Object.keys(POWER)) if (u[k]) box.append(h('dt', {text: POWER[k]}), h('dd', {text: u[k].ma + ' mA', title: String(u[k].hours).replace('.', ',') + ' h gemessen'}));
  if (b.remaining_h) box.append(h('dt', {text: 'Reicht noch etwa'}), h('dd', {text: b.remaining_h + ' h (' + String(b.per_hour).replace('.', ',') + ' % je Stunde)'}));
  $('dusage').hidden = !box.childElementCount;
}
async function rload() {
  try {
    const [r, d] = await Promise.all([api(dq('/api/device/report')), api(dq('/api/device/settings'))]);
    api(dq('/api/device/battery')).then((b) => { sparkline(b.points || []); usage(b); }).catch(() => { sparkline([]); usage({}); });
    $('dshot-at').textContent = r.snapshot_at ? 'aufgenommen ' + ago(r.snapshot_at) : (r.want_snapshot ? 'angefordert' : 'noch kein Bild');
    $('dshot-img').hidden = !r.snapshot_at;
    if (r.snapshot_at) $('dshot-img').src = dq('/api/device/snapshot.png') + (devId ? '&' : '?') + 't=' + r.snapshot_at;
    report = r;
    const fresh = r.seen && Date.now() / 1000 - r.at < 900;
    if (r.seen) {
      setPill($('devpill'), fresh ? 'ok' : '', fresh ? 'Gerät online' : 'Gerät');
      $('devseen').textContent = 'zuletzt ' + ago(r.at) + (r.version ? ' · ' + r.version : '');
      setPill($('o-dev-pill'), fresh ? 'ok' : '', fresh ? 'online' : 'zuletzt ' + ago(r.at));
      $('o-dev').textContent = r.version ? 'Firmware ' + r.version : 'Gemeldet';
      $('o-dev-sub').textContent = 'Zuletzt gemeldet ' + ago(r.at) + ((r.settings && r.settings.model) ? ' · ' + r.settings.model : '');
      $('devinfo').textContent = 'Zuletzt gemeldet ' + ago(r.at) + (r.version ? ' · Firmware ' + r.version : '') + '. Neue Werte übernimmt das Gerät beim nächsten Abgleich; was danach am Gerät eingestellt wird, gilt weiter.';
      if (!$('dbar').classList.contains('dirty')) dshow({start_recent: 3, start_tiles: 31, ...r.settings});
      dstatus(r.status || {}, r.at);
      window.__dstatusAgain = () => dstatus(r.status || {}, r.at);
    } else {
      setPill($('devpill'), '', 'Gerät'); setPill($('o-dev-pill'), '', 'nicht gekoppelt');
      if (!$('dbar').classList.contains('dirty')) dshow(d.settings || {light: 30, warmth: 40, volume: 60, font: 1, light_off_s: 30, sleep_min: 5, dock_light: true, inbox: true, deep_standby: false, inbox_min: 15, start_recent: 3, start_tiles: 31});
    }
    words = r.words || []; wrender();
    remload();
  } catch (e) { $('devinfo').textContent = 'Konnte den Gerätestand nicht laden.'; }
}
const SCREENS = {conversation: 'Gespräch', keyboard: 'Tastatur', chats: 'Chat-Liste', reader: 'Lesemodus', library: 'Bücher',
  notes: 'Notizen', note_edit: 'Notiz', meeting: 'Meeting', settings: 'Einstellungen', sleep: 'Standby', dock: 'Dock',
  workshop: 'Werkstatt', inbox: 'Mitteilungen', image: 'Bild', sources: 'Quellen', setup: 'Einrichtung', network: 'Netzwerk',
  reminders: 'Erinnerungen', audio_test: 'Audio testen', edge_keys: 'Rahmentasten messen'};
const AUDIO = {ready: 'bereit', starting: 'startet …', failed: 'nicht verfügbar'};
const updFailText = (u) => 'auf ' + u.failed + ' fehlgeschlagen' +
  (u.reason === 'rollback' ? ' – nach dem Neustart zurück zur alten Version' : u.reason ? ': ' + u.reason : '');
const vnum = (v) => String(v || '').replace(/^v/, '').split('.').map((x) => parseInt(x, 10) || 0);
const vless = (a, b) => { const x = vnum(a), y = vnum(b); for (let i = 0; i < 3; i++) if ((x[i] || 0) !== (y[i] || 0)) return (x[i] || 0) < (y[i] || 0); return false; };
function dstatus(st, at) {
  const box = $('dstatus'); box.textContent = '';
  const row = (k, v, warn) => { if (v) box.append(h('dt', {text: k}), h('dd', {text: v, style: warn ? 'color:var(--warn,#b45309)' : ''})); };
  // Firmware gegen die neueste bekannte Version (Hub selbst bzw. Update-Quelle)
  const fw = report && report.version;
  if (fw) {
    let newest = upd && upd.current;
    if (upd && upd.latest && (!newest || vless(newest, upd.latest))) newest = upd.latest;
    const old = newest && vless(fw, newest);
    row('Firmware', fw + (old ? ' · veraltet, ' + newest + ' ist verfügbar' : ''), old);
    if (old) setPill($('o-dev-pill'), 'warn', 'Firmware veraltet');
  }
  const up = st.update || {};
  if (up.failed) row('Update', updFailText(up), true);
  else if (up.offer) row('Update', up.offer + ' liegt bereit – installiert sich am Strom in Ruhe oder in den Einstellungen');
  if (up.from) row('Zuletzt aktualisiert', 'von ' + up.from);
  row('Akku', st.battery >= 0 ? st.battery + ' %' + (st.charging ? ' · lädt' : '') : 'unbekannt');
  row('Strom', (st.docked ? 'USB-Strom' : 'Akku') + (st.ma !== undefined && !st.docked && st.ma < 0 ? ' · ' + (-st.ma) + ' mA' : '') +
    (st.mv ? ' · ' + (st.mv / 1000).toFixed(2).replace('.', ',') + ' V' : ''));
  if (st.power) row('Energie', POWER[st.power] || st.power);
  row('Netz', st.online ? 'verbunden' + (st.wifi ? ' · WLAN ' + st.wifi + '/4' : '') : 'offline');
  row('Bildschirm', SCREENS[st.screen] || st.screen);
  row('Offener Chat', st.chat);
  row('Liest', st.book);
  row('Audio', AUDIO[st.audio] || '', st.audio === 'failed');
  if (st.edge_touches && st.edge_touches.length)
    row('Rahmentasten (gemessen)', st.edge_touches.map((p) => 'x ' + p[0] + ' y ' + p[1]).join(' · '));
  row('Warteschlange', st.queued > 1 ? st.queued + ' Fragen warten aufs Netz' : st.queued ? 'eine Frage wartet aufs Netz' : '');
  if (!box.childElementCount) row('Gerät', 'hat noch keinen Zustand gemeldet');
  $('dst-at').textContent = at ? 'gemeldet ' + ago(at) : 'wie zuletzt gemeldet';
}
let wsort = 'n';
function wrender() {
  const f = $('wfilter').value.trim().toLocaleLowerCase('de-DE');
  const box = $('wlist'); box.textContent = '';
  const coll = new Intl.Collator('de-DE', {sensitivity: 'base'});
  const shown = words.filter(([w]) => !f || w.toLocaleLowerCase('de-DE').includes(f))
    .sort(wsort === 'az' ? (a, b) => coll.compare(a[0], b[0]) : (a, b) => b[1] - a[1] || coll.compare(a[0], b[0]));
  // Gruppen: nach Häufigkeit (oft, manchmal, einmal) bzw. nach Anfangsbuchstaben
  const groups = new Map();
  for (const e of shown) {
    const [w, n] = e;
    const key = wsort === 'az' ? (w[0] || '#').toLocaleUpperCase('de-DE').normalize('NFD')[0]
                               : n >= 4 ? 'Oft genutzt' : n >= 2 ? 'Manchmal' : 'Einmal';
    if (!groups.has(key)) groups.set(key, []);
    groups.get(key).push(e);
  }
  for (const [key, list] of groups) {
    const chips = h('div', {class: 'chips'});
    for (const [w, n] of list)
      chips.append(h('span', {class: 'chip'}, w, h('small', {text: '×' + n}),
        h('button', {title: w + ' vergessen', 'aria-label': w + ' vergessen', text: '✕', onclick: () => wforget({words: [w]}, '„' + w + '“ wird vergessen.')})));
    box.append(h('section', {class: 'wgroup'}, h('h3', {}, key, h('small', {text: String(list.length)})), chips));
  }
  if (!shown.length) box.append(h('div', {class: 'empty', style: 'width:100%'}, f ? 'Kein Wort passt zur Suche.' : report && report.seen ? 'Noch keine eigenen Wörter.' : 'Das Gerät hat noch nichts gemeldet.'));
  $('wall').disabled = !words.length;
  $('wcount').textContent = words.length + ' Wörter' + (report && report.seen ? ' · ' + (report.pairs || 0) + ' Wortfolgen' : '') + (report && report.pending ? ' · Löschung wartet' : '');
}
for (const b of document.querySelectorAll('#wsort button'))
  b.onclick = () => {
    wsort = b.dataset.s;
    for (const x of document.querySelectorAll('#wsort button')) x.classList.toggle('on', x === b);
    wrender();
  };
$('wfilter').oninput = wrender;
async function wforget(body, msg) {
  try { await api(dq('/api/device/words/forget'), {method: 'POST', body}); await rload(); toast(msg + ' Das Gerät setzt es beim nächsten Abgleich um.'); }
  catch (e) { toast('Löschen fehlgeschlagen.', true); }
}
$('wall').onclick = async () => {
  if (await ask({title: 'Alle eigenen Wörter vergessen?', text: 'Das Gerät vergisst alle gelernten Wörter und Wortfolgen. Das lässt sich nicht rückgängig machen.', ok: 'Alle vergessen', danger: true}))
    wforget({all: true}, 'Alle Wörter werden vergessen.');
};

// ---------------------------------------------------------------- Schnellstart-Kacheln
const QDEF = [
  {label: 'Nachrichten', prompt: 'Was sind die wichtigsten Nachrichten von heute? Fasse die 5 wichtigsten Meldungen kurz zusammen, mit Quelle.', web: true, edit: false},
  {label: 'Wetter heute', prompt: 'Wie wird das Wetter heute und morgen bei mir? Kurz, mit Temperaturen und Regenrisiko.', web: true, edit: false},
  {label: 'Übersetzen', prompt: 'Übersetze ins Englische: ', web: false, edit: true},
  {label: 'Einfach erklärt', prompt: 'Erkläre mir einfach und kurz: ', web: false, edit: true}];
let quick = [], qloaded = false;
function qrender() {
  const box = $('qrows'); box.textContent = '';
  quick.forEach((q, i) => {
    // Das Namensfeld sieht aus wie die Kachel am Gerät (schwarzer Rahmen, halbfett)
    const label = h('input', {class: 'input qlabel', type: 'text', maxLength: 40, value: q.label, placeholder: 'Name der Kachel', 'aria-label': 'Name der Kachel',
      oninput: () => { q.label = label.value; }});
    const prompt = h('textarea', {class: 'input', maxLength: 1000, value: q.prompt, placeholder: 'Frage an den Assistenten', 'aria-label': 'Frage', oninput: () => { q.prompt = prompt.value; }});
    const sw = (k, t) => { const c = h('input', {type: 'checkbox', checked: q[k], onchange: () => { q[k] = c.checked; }}); return h('label', {class: 'switch'}, c, t); };
    const move = (d) => () => { [quick[i + d], quick[i]] = [quick[i], quick[i + d]]; qrender(); };
    box.append(h('div', {class: 'qcard'},
      h('div', {class: 'qhead'}, h('b', {text: 'Kachel ' + (i + 1)}),
        h('button', {class: 'btn sm icon ghost', title: 'nach vorn', 'aria-label': 'nach vorn', text: '↑', disabled: i === 0, onclick: move(-1)}),
        h('button', {class: 'btn sm icon ghost', title: 'nach hinten', 'aria-label': 'nach hinten', text: '↓', disabled: i === quick.length - 1, onclick: move(1)}),
        h('button', {class: 'btn sm icon ghost', title: 'löschen', 'aria-label': 'Kachel löschen', text: '✕', onclick: () => { quick.splice(i, 1); qrender(); }})),
      label, prompt, h('div', {class: 'opts'}, sw('web', 'Websuche'), sw('edit', 'erst bearbeiten'))));
  });
  if (!quick.length) box.append(h('div', {class: 'empty'}, 'Keine Kacheln – „+ Kachel“ legt eine an.'));
  $('qadd').disabled = quick.length >= 8; $('qcount').textContent = quick.length + '/8';
}
// ---------------------------------------------------------------- Gerät: Erinnerungen (/api/device/reminders)
let rems = {rev: 0, items: []};
const remWhen = (at) => new Date(at * 1000).toLocaleString('de-DE', {weekday: 'short', day: '2-digit', month: '2-digit', hour: '2-digit', minute: '2-digit'});
async function remload() {
  try { rems = await api(dq('/api/device/reminders')); } catch (e) { rems = {rev: 0, items: []}; }
  remrender();
}
function remrender() {
  const box = $('remlist'); box.textContent = '';
  const now = Date.now() / 1000;
  for (const r of rems.items)
    box.append(h('div', {class: 'row item' + (r.at < now ? ' muted' : '')},
      h('span', {class: 'num', style: 'min-width:150px', text: remWhen(r.at)}), h('span', {style: 'flex:1', text: r.text}),
      h('button', {class: 'btn ghost sm', title: 'Löschen', 'aria-label': '„' + r.text + '“ löschen', text: '✕',
        onclick: () => remput(rems.items.filter((x) => x.id !== r.id), 'Gelöscht. Das Gerät übernimmt es beim nächsten Abgleich.')})));
  if (!rems.items.length) box.append(h('div', {class: 'empty'}, 'Keine Erinnerungen.'));
  $('remcount').textContent = String(rems.items.length);
}
async function remput(items, done) {
  try { rems = await api(dq('/api/device/reminders'), {method: 'PUT', body: {base_rev: rems.rev, items}}); remrender(); toast(done); return true; }
  catch (e) {
    toast(e.status === 409 ? 'Das Gerät hat inzwischen etwas geändert – Liste neu geladen.' : (e.message || 'Speichern fehlgeschlagen.'), true);
    remload(); return false;
  }
}
$('remform').onsubmit = async (e) => {
  e.preventDefault();
  const at = Math.floor(new Date($('remat').value).getTime() / 1000), text = $('remtext').value.trim();
  if (!at || !text) return;
  const id = 'h-' + Date.now().toString(36) + Math.random().toString(36).slice(2, 6);
  if (await remput([...rems.items, {id, at, text}], 'Erinnerung gespeichert.')) { $('remtext').value = ''; }
};

async function qload() {
  try { const d = await api('/api/device/quick'); quick = (d.actions || QDEF).map((q) => ({...q})); if (d.error) toast(d.error, true); }
  catch (e) { quick = QDEF.map((q) => ({...q})); toast('Konnte Kacheln nicht laden.', true); }
  qloaded = true; qrender();
}
async function qput(body, done) {
  try { const d = await api('/api/device/quick', {method: 'PUT', body}); quick = (d.actions || QDEF).map((q) => ({...q})); qrender(); toast(done); }
  catch (e) { toast(e.message || 'Speichern fehlgeschlagen.', true); }
}
$('qadd').onclick = () => { if (quick.length < 8) { quick.push({label: '', prompt: '', web: false, edit: false}); qrender(); $('qrows').lastChild.querySelector('input').focus(); } };
$('qsave').onclick = () => qput({actions: quick}, 'Gespeichert. Das Gerät übernimmt die Kacheln beim nächsten Verbinden.');
$('qreset').onclick = async () => { if (await ask({title: 'Vorgaben wiederherstellen?', text: 'Deine Kacheln werden durch die vier Vorgaben ersetzt.', ok: 'Wiederherstellen'})) qput({actions: null}, 'Vorgaben wiederhergestellt.'); };

// ---------------------------------------------------------------- Bücher und Foto
let bdir = '', bdata = {books: [], folders: []};
const ICON_DIR = '<svg viewBox="0 0 24 24"><path d="M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/></svg>';
const ICON_BOOK = '<svg viewBox="0 0 24 24"><path d="M5 4h11a3 3 0 0 1 3 3v13H8a3 3 0 0 1-3-3zM5 17a3 3 0 0 1 3-3h11"/></svg>';
const icon = (svg) => { const s = h('span', {class: 'ficon', 'aria-hidden': 'true'}); s.innerHTML = svg; return s; };  // feste SVGs aus dem Code
const inDir = (f, dir) => f === dir || (dir === '' ? true : f.startsWith(dir + '/'));
const dirName = (f) => f.split('/').pop();
async function bmove(id, folder) {
  try { await api('/api/books/' + id, {method: 'PATCH', body: {folder}}); toast(folder ? 'Verschoben nach „' + folder + '“.' : 'Verschoben nach „Alle Bücher“.'); }
  catch (e) { toast(e.message, true); }
  bload();
}
// PDF-Darstellung: Text mit Bildern, ganze Seiten oder halbe Seiten quer (größere Schrift)
const BMODES = [['text', 'Text mit Bildern'], ['seiten', 'Ganze Seiten'], ['quer', 'Seiten quer (größer)']];
function bmodeSelect(b) {
  const sel = h('select', {class: 'input bmode', 'aria-label': 'Darstellung am Gerät',
    title: !b.pages_view ? 'Für die Seitenansicht das PDF neu hochladen (ältere Uploads ohne Originaldatei)'
      : !b.has_text ? 'Gescanntes PDF ohne Text – nur als Seiten lesbar' : 'Darstellung am Gerät'},
    BMODES.map(([v, label]) => h('option', {value: v, text: label,
      disabled: (v !== 'text' && !b.pages_view) || (v === 'text' && !b.has_text)})));
  sel.value = b.mode || 'text';
  sel.onchange = async () => {
    try { await api('/api/books/' + b.id, {method: 'PATCH', body: {mode: sel.value}}); toast('Darstellung geändert. Am Gerät beim nächsten Öffnen des Buchs.'); }
    catch (e) { toast(e.message, true); }
    bload();
  };
  return sel;
}
function brender() {
  const d = bdata, q = $('bsearch').value.trim().toLowerCase();
  // Brotkrumen
  const cr = $('bcrumbs'); cr.textContent = '';
  const parts = bdir ? bdir.split('/') : [];
  const crumb = (label, path) => {
    const b = h('button', {type: 'button', class: path === bdir ? 'cur' : '', text: label, onclick: () => { bdir = path; brender(); }});
    dropTarget(b, path);
    return b;
  };
  cr.append(crumb('Alle Bücher', ''));
  parts.forEach((p, i) => cr.append(h('span', {class: 'sep', text: '›'}), crumb(p, parts.slice(0, i + 1).join('/'))));
  $('bdroptext').textContent = 'EPUB oder PDF hierher ziehen oder auswählen' + (bdir ? ' – landet in „' + dirName(bdir) + '“' : '');

  const box = $('blist'); box.textContent = '';
  let folders, books;
  if (q) {   // Suche über alle Ordner
    folders = d.folders.filter((f) => dirName(f).toLowerCase().includes(q));
    books = d.books.filter((b) => [b.title, b.author, b.file].join(' ').toLowerCase().includes(q));
  } else {
    folders = d.folders.filter((f) => f.startsWith(bdir ? bdir + '/' : '') && !f.slice(bdir ? bdir.length + 1 : 0).includes('/') && f !== bdir);
    books = d.books.filter((b) => (b.folder || '') === bdir);
  }
  for (const f of folders) {
    const n = d.books.filter((b) => inDir(b.folder || '', f)).length;
    const row = h('div', {class: 'item clickable folder', tabindex: 0, role: 'button', onclick: () => { bdir = f; $('bsearch').value = ''; brender(); },
      onkeydown: (e) => { if (e.key === 'Enter') { bdir = f; brender(); } }},
      icon(ICON_DIR),
      h('div', {class: 'main'}, h('div', {class: 'title', text: q ? f.replaceAll('/', ' › ') : dirName(f)}), h('div', {class: 'meta', text: n === 1 ? '1 Buch' : n + ' Bücher'})),
      h('button', {class: 'btn sm ghost', text: 'Umbenennen', onclick: async (e) => {
        e.stopPropagation();
        const to = await ask({title: 'Ordner umbenennen oder verschieben', text: 'Mit „/“ verschachteln, z. B. „Romane/Krimis“.', ok: 'Speichern', line: {value: f, list: d.folders}});
        if (to === false || to === f) return;
        try { await api('/api/books/folders/move', {method: 'POST', body: {from: f, to}}); toast('Ordner geändert.'); } catch (err) { toast(err.message, true); }
        bload();
      }}),
      h('button', {class: 'btn sm ghost', text: 'Auflösen', title: 'Ordner entfernen, Inhalt eine Ebene nach oben', onclick: async (e) => {
        e.stopPropagation();
        if (!await ask({title: 'Ordner auflösen?', text: `„${dirName(f)}“ verschwindet, die ${n === 1 ? '1 Buch wandert' : n + ' Bücher wandern'} eine Ebene nach oben. Gelöscht wird nichts.`, ok: 'Auflösen'})) return;
        try { await api('/api/books/folders/move', {method: 'POST', body: {from: f, dissolve: true}}); toast('Ordner aufgelöst.'); } catch (err) { toast(err.message, true); }
        bload();
      }}));
    dropTarget(row, f);
    box.append(row);
  }
  for (const b of books) {
    const row = h('div', {class: 'item book', draggable: 'true',
      ondragstart: (e) => { e.dataTransfer.setData('text/x-owui-book', b.id); e.dataTransfer.effectAllowed = 'move'; row.classList.add('dragging'); },
      ondragend: () => row.classList.remove('dragging')},
      icon(ICON_BOOK),
      h('div', {class: 'main'}, h('div', {class: 'title', text: b.title || b.file || b.id}),
        h('div', {class: 'meta', text: [b.author, b.chapters.length + ' Kapitel', q && b.folder ? '› ' + b.folder.replaceAll('/', ' › ') : ''].filter(Boolean).join(' · ')})),
      h('span', {class: 'badge', text: (b.format || 'epub').toUpperCase()}),
      b.format === 'pdf' ? bmodeSelect(b) : null,
      h('button', {class: 'btn sm ghost', text: 'Verschieben', onclick: async () => {
        const to = await ask({title: 'Verschieben nach …', text: 'Ordner wählen oder neuen Namen eingeben. Leer = „Alle Bücher“.', ok: 'Verschieben',
          line: {value: b.folder || '', placeholder: 'z. B. Romane/Krimis', list: d.folders}});
        if (to !== false && to !== (b.folder || '')) bmove(b.id, to);
      }}),
      h('button', {class: 'btn sm ghost danger', text: 'Löschen', onclick: async () => {
        if (!await ask({title: 'Buch löschen?', text: '„' + (b.title || b.id) + '“ wird aus dem Hub gelöscht.', ok: 'Löschen', danger: true})) return;
        try { await api('/api/books/' + b.id, {method: 'DELETE'}); toast('Gelöscht.'); } catch (e) { toast(e.message, true); }
        bload();
      }}));
    box.append(row);
  }
  if (!folders.length && !books.length)
    box.append(h('div', {class: 'empty'}, h('b', {text: q ? 'Nichts gefunden' : bdir ? 'Ordner ist leer' : 'Noch keine Bücher'}),
      q ? 'Anderen Suchbegriff versuchen.' : bdir ? 'Bücher hierher ziehen oder oben hochladen.' : 'EPUB- oder PDF-Dateien oben ablegen.'));
  else if (!q && books.length && d.folders.length) box.append(h('p', {class: 'muted tiny hint-drag', text: 'Tipp: Bücher lassen sich auf einen Ordner oder in der Leiste oben auf einen übergeordneten Ordner ziehen.'}));
}
function dropTarget(el, folder) {
  el.addEventListener('dragover', (e) => { if (e.dataTransfer.types.includes('text/x-owui-book')) { e.preventDefault(); el.classList.add('over'); } });
  el.addEventListener('dragleave', () => el.classList.remove('over'));
  el.addEventListener('drop', (e) => {
    const id = e.dataTransfer.getData('text/x-owui-book'); el.classList.remove('over');
    if (id) { e.preventDefault(); e.stopPropagation(); bmove(id, folder); }
  });
}
async function bload() {
  try {
    bdata = await api('/api/books');
    bdata.folders = bdata.folders || [];
    $('o-books').textContent = bdata.books.length === 1 ? '1 Buch' : bdata.books.length + ' Bücher';
    if (bdir && !bdata.folders.includes(bdir)) bdir = '';
    brender();
  } catch (e) { $('o-books').textContent = '–'; }
}
$('bsearch').oninput = brender;
$('bnewdir').onclick = async () => {
  const name = await ask({title: 'Neuer Ordner', text: bdir ? 'Wird in „' + dirName(bdir) + '“ angelegt.' : 'Mit „/“ lassen sich Unterordner anlegen.', ok: 'Anlegen', line: {placeholder: 'z. B. Krimis'}});
  if (!name) return;
  try { const r = await api('/api/books/folders', {method: 'POST', body: {path: (bdir ? bdir + '/' : '') + name}}); bdir = r.path; toast('Ordner angelegt.'); }
  catch (e) { toast(e.message, true); }
  bload();
};
const BOOK_FILE = /\.(epub|pdf)$/i;
async function upload(files) {
  for (const f of files) {
    toast('„' + f.name + '“ wird umgewandelt …');
    try {
      const d = await api('/api/books', {method: 'POST', body: f, headers: {'Content-Type': /\.pdf$/i.test(f.name) ? 'application/pdf' : 'application/epub+zip',
        'X-Filename': encodeURIComponent(f.name), 'X-Folder': encodeURIComponent(bdir)}});
      toast('„' + d.title + '“ hinzugefügt (' + d.chapters + ' Kapitel).');
    } catch (e) { toast(f.name + ': ' + (e.message || 'Hochladen fehlgeschlagen.'), true); }
  }
  $('bfile').value = ''; bload();
}
$('bfile').onchange = () => upload([...$('bfile').files]);
const drop = $('bdrop');
drop.addEventListener('dragover', (e) => { if (e.dataTransfer.types.includes('Files')) { e.preventDefault(); drop.classList.add('over'); } });
drop.addEventListener('dragleave', () => drop.classList.remove('over'));
drop.addEventListener('drop', (e) => {
  if (!e.dataTransfer.files.length) return;
  e.preventDefault(); drop.classList.remove('over');
  const files = [...e.dataTransfer.files], ok = files.filter((f) => BOOK_FILE.test(f.name));
  if (ok.length < files.length) toast('Nur EPUB und PDF werden übernommen.', true);
  upload(ok);
});
function photoQr() {
  const url = new URL('photo.html', location.href).href;
  $('purl').textContent = url;
  if (window.qrcode && !$('pqr').firstChild) {
    const q = qrcode(0, 'M'); q.addData(url); q.make();
    $('pqr').innerHTML = q.createSvgTag({cellSize: 4, margin: 0, scalable: true});  // SVG aus der Bibliothek, Inhalt ist die eigene Adresse
  }
}

// ---------------------------------------------------------------- Kopplung
let ptimer = null;
async function pload() {
  try {
    const d = await api('/api/pair');
    $('p-steps').hidden = d.accounts; $('p-acc').hidden = !d.accounts;
    $('p-intro').textContent = d.accounts ? 'Ältere Geräte, die noch mit dem Hub-Schlüssel laufen.'
      : 'Ein neues Gerät mit dem Hub koppeln. Es bekommt die Adressen deiner OpenWebUI, den API-Schlüssel und ein eigenes Zugangstoken für den Hub.';
    $('p-list-title').textContent = d.accounts ? 'Ältere Geräte ohne Konto' : 'Gekoppelte Geräte';
    if (!$('pu1').value) $('pu1').value = d.url_primary || '';
    if (!$('pu2').value) $('pu2').value = d.url_secondary || '';
    if (!d.key_set) $('pmsg').textContent = 'Im Hub ist kein API-Schlüssel gesetzt (OWUI_API_KEY).';
    if (!$('pbox').hidden && !d.code_active) { $('pbox').hidden = true; clearInterval(ptimer); toast('Code verwendet oder abgelaufen.'); }
    const box = $('plist'); box.textContent = '';
    for (const dev of d.devices)
      box.append(h('div', {class: 'item'},
        h('div', {class: 'main'}, h('div', {class: 'title', text: dev.name}), h('div', {class: 'meta', text: 'gekoppelt ' + new Date(dev.created * 1000).toLocaleString('de-DE', {dateStyle: 'medium', timeStyle: 'short'})})),
        d.accounts && h('button', {class: 'btn sm', text: 'Konto zuordnen', onclick: () => padopt(dev)}),
        h('button', {class: 'btn sm danger', text: 'Entfernen', onclick: async () => {
          if (!await ask({title: 'Gerät entfernen?', text: '„' + dev.name + '“ kommt dann nicht mehr an Bücher, Fotos und Einstellungen im Hub.', ok: 'Entfernen', danger: true})) return;
          await api('/api/pair/devices/' + dev.id, {method: 'DELETE'}).catch((e) => toast(e.message, true)); pload();
        }})));
    if (!d.devices.length) box.append(h('div', {class: 'empty'}, d.accounts ? 'Keine älteren Geräte.' : 'Noch kein Gerät gekoppelt.'));
  } catch (e) { $('pmsg').textContent = 'Kopplung nicht erreichbar.'; }
}
// Älteres Gerät einem Konto zuordnen: es stellt beim nächsten Abgleich auf den Hub-Zugang dieser Person um
async function padopt(dev) {
  let users;
  try { users = (await api('/api/accounts')).users; } catch (e) { toast(e.message, true); return; }
  if (!users.length) { toast('Noch kein Konto im Hub – die Person muss sich zuerst einmal anmelden.', true); return; }
  const uid = await ask({title: '„' + dev.name + '“ einem Konto zuordnen', ok: 'Zuordnen',
    text: 'Das Gerät nutzt danach den OpenWebUI-Zugang dieser Person und sieht ihre Chats und Mitteilungen. Beim nächsten Abgleich (wach, im WLAN) stellt es um und startet einmal neu; den Schlüssel des Hubs vergisst es dabei.',
    choose: users.map((u) => ({value: u.id, label: (u.name || u.email) + ' · ' + u.email + (u.access ? '' : ' · noch kein Zugang')}))});
  if (!uid) return;
  try { await api('/api/devices/' + dev.id + '/owner', {method: 'POST', body: {user: uid}}); toast('Zugeordnet. Das Gerät stellt beim nächsten Abgleich um.'); }
  catch (e) { toast(e.message, true); }
  pload();
}
$('pgo').onclick = async () => {
  let d;
  try { d = await api('/api/pair/code', {method: 'POST', body: {url_primary: $('pu1').value, url_secondary: $('pu2').value}}); }
  catch (e) { toast(e.message || 'Code konnte nicht erzeugt werden.', true); return; }
  $('pbox').hidden = false; $('pcode').textContent = d.code.slice(0, 3) + ' ' + d.code.slice(3); $('pcode').dataset.code = d.code; $('pmsg').textContent = '';
  let left = d.expires_in; clearInterval(ptimer);
  const tick = () => {
    if (left <= 0) { $('pbox').hidden = true; clearInterval(ptimer); toast('Code abgelaufen.'); return; }
    setPill($('pleft'), left < 60 ? 'warn' : '', 'noch ' + Math.floor(left / 60) + ':' + String(left % 60).padStart(2, '0'));
    if (left % 5 === 0) pload();
    left--;
  };
  tick(); ptimer = setInterval(tick, 1000);
};
$('pcopy').onclick = async () => { try { await navigator.clipboard.writeText($('pcode').dataset.code); toast('Code kopiert.'); } catch (e) { toast('Kopieren nicht möglich.', true); } };

// ---------------------------------------------------------------- Verbindung prüfen und Geschwindigkeit
function owuiTile() {
  let st = null; try { st = JSON.parse(localStorage.getItem('owui-ink-selftest')); } catch (e) { /* nichts gespeichert */ }
  if (!st) return;
  setPill($('o-owui-pill'), st.ok ? 'ok' : 'err', st.ok ? 'bereit' : 'Problem');
  $('o-owui').textContent = st.ok ? 'Alles bereit' : 'Es fehlt etwas';
  $('o-owui-sub').textContent = 'Geprüft ' + ago(st.at) + (st.ok ? '' : ' – Details unter System.');
}
$('stgo').onclick = async () => {
  $('stmsg').textContent = 'Prüfe …'; $('stlist').textContent = ''; $('stgo').disabled = true;
  try {
    const d = await api('/api/selftest', {method: 'POST', body: {ask: $('stask').checked}});
    for (const c of d.checks)
      $('stlist').append(h('div', {class: 'item'},
        h('span', {class: 'pill ' + (c.ok === true ? 'ok' : c.ok === false ? 'err' : ''), text: c.ok === true ? 'ok' : c.ok === false ? 'fehlt' : '–'}),
        h('div', {class: 'main'}, h('div', {class: 'title', text: c.label}), h('div', {class: 'meta', text: c.detail})),
        c.ms != null ? h('span', {class: 'muted small num', text: ms(c.ms)}) : null));
    $('stmsg').textContent = d.ok ? 'Alles bereit für das Gerät.' : 'Es fehlt noch etwas.';
    localStorage.setItem('owui-ink-selftest', JSON.stringify({ok: d.ok, at: Date.now() / 1000})); owuiTile();
    $('spmodels').textContent = '';
    (d.models || []).forEach((m, i) => $('spmodels').append(h('label', {class: 'check'}, h('input', {type: 'checkbox', value: m.id, checked: i < 2}), m.name)));
    $('stspeed').hidden = !(d.models || []).length;
  } catch (e) { $('stmsg').textContent = e.message || 'Hub nicht erreichbar.'; }
  finally { $('stgo').disabled = false; }
};
$('spgo').onclick = async () => {
  const ids = [...$('spmodels').querySelectorAll('input:checked')].map((c) => c.value).slice(0, 4);
  if (!ids.length) { toast('Bitte mindestens ein Modell wählen.', true); return; }
  $('spmsg').textContent = 'Messe ' + ids.length + (ids.length > 1 ? ' Modelle nacheinander …' : ' Modell …'); $('splist').textContent = ''; $('spgo').disabled = true;
  try {
    const d = await api('/api/selftest/speed', {method: 'POST', body: {models: ids}});
    const names = Object.fromEntries([...$('spmodels').querySelectorAll('label')].map((l) => [l.querySelector('input').value, l.textContent.trim()]));
    const max = Math.max(1, ...d.results.map((x) => x.total_ms || 0));
    const best = Math.min(...d.results.filter((x) => x.first_ms != null).map((x) => x.first_ms));
    for (const x of d.results) {
      const track = h('div', {class: 'track'});
      if (x.total_ms != null) track.append(h('i', {style: `width:${100 * x.total_ms / max}%`}));
      if (x.first_ms != null) track.append(h('em', {style: `width:${100 * x.first_ms / max}%`}));
      $('splist').append(h('div', {class: 'b'},
        h('div', {class: 'b-head'}, h('b', {}, (names[x.model] || x.model) + ' ', x.first_ms === best && d.results.length > 1 ? h('span', {class: 'pill ok', text: 'am schnellsten'}) : null,
          x.ok === false ? h('span', {class: 'pill err', text: 'Fehler'}) : null),
          h('span', {class: 'muted small num', text: 'erstes Wort ' + ms(x.first_ms) + ' · fertig ' + ms(x.total_ms)})),
        track, x.detail ? h('span', {class: 'muted tiny', text: x.detail}) : null));
    }
    $('spmsg').textContent = '';
  } catch (e) { $('spmsg').textContent = e.message || 'Hub nicht erreichbar.'; }
  finally { $('spgo').disabled = false; }
};

// ---------------------------------------------------------------- Werkstatt
const WS = {wartet: ['', 'wartet'], arbeitet: ['busy ink', 'arbeitet'], 'prüft': ['busy ink', 'prüft'], bereit: ['ok', 'bereit'],
  fehlgeschlagen: ['err', 'fehlgeschlagen'], 'übernimmt': ['busy ink', 'übernimmt'], 'übernommen': ['ok', 'übernommen'], verworfen: ['', 'verworfen'], geplant: ['warn', 'Plan bereit']};
const wpill = (s) => h('span', {class: 'pill ' + (WS[s] || [''])[0], text: (WS[s] || ['', s])[1]});
let wsel = null, wes = null, wlast = null, wdiff = null, wtimer = null, wstimer = null;
async function wstatus() {
  // Werkstatt nur zeigen, wenn der Hub sie kennt (404 = nicht eingerichtet)
  try {
    const st = await api('/api/werkstatt/status');
    document.querySelector('#nav a[data-s="werkstatt"]').hidden = false; $('o-werk-tile').hidden = false;
    let hv = '';
    try { hv = (await (await fetch('/health', {cache: 'no-store'})).json()).version || ''; } catch (e) {}
    const wv = st.version || '';
    $('wstat').title = st.agent_log || '';
    setPill($('wstat'), st.agent ? 'ok' : 'warn', (st.agent ? 'Agent läuft' + (st.model ? ' · ' + st.model : '') : 'Agent nicht erreichbar') + (wv ? ' · Werkstatt ' + wv : ''));
    // Startet der Agent gerade neu (nach dem Speichern, nach einem Update), bald noch einmal fragen
    clearTimeout(wstimer);
    if (!st.agent) wstimer = setTimeout(() => { if (current === 'werkstatt') wstatus(); }, 10000);
    const old = hv && wv !== hv;
    $('wver').hidden = !old;
    if (old) $('wver').textContent = 'Werkstatt-Image ' + (wv ? 'ist ' + wv : 'meldet keine Version (älter als 0.18.14)') + ', der Hub ist ' + hv +
      '. Im Werkstatt-Stack „Update the stack“ mit „Re-pull image“ ausführen – sonst laufen alte Fehler weiter.';
    return true;
  } catch (e) {
    document.querySelector('#nav a[data-s="werkstatt"]').hidden = true; $('o-werk-tile').hidden = true;
    if (current === 'werkstatt') location.hash = '#uebersicht';
    return false;
  }
}
const SRC = {hub: 'im Hub gesetzt', stack: 'aus dem Stack', '': 'fehlt'};
let wllmcfg = null;
async function wllmload(open) {
  try { wllmcfg = await api('/api/werkstatt/config'); } catch (e) { return; }  // ältere Werkstatt ohne Einstellungen
  $('wllmbtn').hidden = false;
  const c = wllmcfg;
  $('wllm-url').value = c.source.url === 'hub' ? c.url : '';
  $('wllm-url').placeholder = c.stack.url || 'http://open-webui:8080/api';
  $('wllm-model').value = c.source.model === 'hub' ? c.model : '';
  $('wllm-model').placeholder = c.stack.model || 'Modell-ID wie in OpenWebUI';
  $('wllm-key').value = '';
  $('wllm-key').placeholder = c.key_set ? 'gesetzt – leer lassen = unverändert' : 'sk-…';
  for (const k of ['url', 'model', 'key']) $('wllm-src-' + k).textContent = SRC[c.source[k]] || '';
  if (open || !c.url || !c.model) wllmshow(true);
}
function wllmshow(on) { $('wllm').hidden = !on; $('wllmbtn').setAttribute('aria-expanded', String(on)); }
async function wllmsave(e) {
  e.preventDefault();
  const body = {url: $('wllm-url').value.trim(), model: $('wllm-model').value.trim()};
  if ($('wllm-key').value.trim()) body.key = $('wllm-key').value.trim();
  $('wllm-save').disabled = true;
  try {
    await api('/api/werkstatt/config', {method: 'POST', body});
    toast('Gespeichert – Agent ist neu gestartet.');
    await wllmload(true); wstatus(); await wcheck();
  } catch (err) { toast(err.message, true); } finally { $('wllm-save').disabled = false; }
}
async function wllmreset() {
  if (!confirm('Adresse, Modell und Schlüssel aus dem Hub löschen und die Werte aus dem Stack nehmen?')) return;
  try { await api('/api/werkstatt/config/reset', {method: 'POST', body: {}}); toast('Zurückgesetzt – Werte aus dem Stack.'); await wllmload(true); wstatus(); }
  catch (err) { toast(err.message, true); }
}
async function wllmmodels() {
  const body = {};
  if ($('wllm-url').value.trim()) body.url = $('wllm-url').value.trim();
  if ($('wllm-key').value.trim()) body.key = $('wllm-key').value.trim();
  $('wllm-load').disabled = true;
  try {
    const r = await api('/api/werkstatt/models', {method: 'POST', body});
    $('wllm-models').replaceChildren(...r.models.map((m) => h('option', {value: m})));
    toast(r.models.length + ' Modelle gefunden – im Feld Modell auswählen.');
    $('wllm-model').focus();
  } catch (err) { toast(err.message, true); } finally { $('wllm-load').disabled = false; }
}
async function wcheck() {
  const b = $('wcheck'), out = $('wcheckres');
  b.disabled = true; out.hidden = false; out.className = 'note'; out.textContent = 'Teste die Verbindung zum Modell … (bis 3 min, ein großes Modell lädt beim ersten Mal länger)';
  try {
    const r = await api('/api/werkstatt/check', {method: 'POST', body: {}});
    out.className = 'note ' + (r.ok ? 'ok' : 'err');
    const head = r.ok ? `Modell antwortet: ${r.model || '?'} (${r.seconds} s über den Agenten) – die Werkstatt ist einsatzbereit.`
      : `Modell ${r.model || '?'} antwortet nicht: ${r.error}` + (r.hint ? `. ${r.hint}.` : '');
    const steps = (r.steps || []).map((s) => h('li', {class: s.ok ? 'ok' : 'err',
      text: `${s.ok ? '✓' : '✗'} ${s.name}${s.detail ? ': ' + s.detail : ''}${s.seconds != null ? ` (${s.seconds} s)` : ''}`}));
    out.replaceChildren(h('div', {text: head}), ...(steps.length ? [h('ul', {class: 'wcheck-steps'}, steps)] : []),
      ...(r.log ? [h('div', {class: 'wcheck-logh', text: 'Letzte Ausgabe des Agenten:'}), h('pre', {class: 'wcheck-log', text: r.log})] : []));
    if (!r.ok && wllmcfg) wllmshow(true);
  } catch (e) {
    out.className = 'note err'; out.textContent = 'Test nicht möglich: ' + e.message;
  } finally { b.disabled = false; wstatus(); }   // Anzeige oben zum Testergebnis passend
}
async function wload() {
  let d;
  try { d = await api('/api/werkstatt/tasks'); } catch (e) { if (e.status === 404) { wstatus(); return; } toast('Werkstatt: ' + e.message, true); return; }
  const running = d.tasks.filter((t) => ['wartet', 'arbeitet', 'prüft', 'übernimmt'].includes(t.state));
  const ready = d.tasks.filter((t) => t.state === 'bereit');
  const planned = d.tasks.filter((t) => t.state === 'geplant');
  setPill($('o-werk-pill'), running.length ? 'busy ink' : ready.length ? 'ok' : '', running.length ? 'arbeitet' : ready.length ? 'bereit' : 'ruhig');
  $('o-werk').textContent = running.length ? '#' + running[0].id + ' ' + running[0].title : ready.length ? ready.length + ' zum Übernehmen' : d.tasks.length + ' Aufträge';
  $('o-werk-sub').textContent = running.length ? running[0].detail || '' : ready.length ? 'Geprüft, wartet auf „Übernehmen“.' : planned.length ? planned.length + ' Plan wartet auf „Plan umsetzen“.' : 'Neuen Auftrag geben.';
  const active = running[0] || ready[0] || planned[0];
  $('o-werk-tile').href = active ? '#werkstatt/' + active.id : '#werkstatt';
  const dot = document.querySelector('#nav a[data-s="werkstatt"] .dot');
  if ((ready.length || planned.length) && !dot) document.querySelector('#nav a[data-s="werkstatt"]').append(h('span', {class: 'dot', title: 'Auftrag bereit'}));
  if (!ready.length && !planned.length && dot) dot.remove();
  wrenderList(d);
  if (wsel) wshow(await api('/api/werkstatt/tasks/' + wsel + '?log=200'));
}
// Liste: Gruppen (Braucht dich · Läuft · Fehlgeschlagen · Erledigt), Filter, Erledigte eingeklappt
const WGROUPS = [['need', 'Braucht dich', ['bereit', 'geplant']], ['run', 'Läuft', ['wartet', 'arbeitet', 'prüft', 'übernimmt']],
  ['fail', 'Fehlgeschlagen', ['fehlgeschlagen']], ['done', 'Erledigt', ['übernommen', 'verworfen']]];
const WFILTERS = {alle: ['need', 'run', 'fail', 'done'], offen: ['need', 'run'], fehl: ['fail'], erledigt: ['done']};
let wfilter = localStorage.getItem('owui.wfilter') || 'alle', wdoneOpen = false, wlistData = null;
if (!WFILTERS[wfilter]) wfilter = 'alle';
function wgroupOf(t) { return (WGROUPS.find(([, , st]) => st.includes(t.state)) || WGROUPS[3])[0]; }
function wrow(t, preview) {
  const meta = [t.updated ? ago(t.updated) : '', t.detail || ''].filter(Boolean).join(' · ');
  return h('div', {class: 'item clickable wrow' + (t.id === wsel ? ' sel' : ''), tabindex: 0, role: 'button', title: t.title,
    onclick: () => wopen(t.id), onkeydown: (e) => { if (e.key === 'Enter') wopen(t.id); }},
    h('span', {class: 'wid', text: '#' + t.id}),
    h('div', {class: 'main'}, h('div', {class: 'title', text: t.title}), meta ? h('div', {class: 'meta clamp1', text: meta}) : null),
    preview === t.id ? h('span', {class: 'badge', text: 'Vorschau'}) : null, wpill(t.state));
}
function wrenderList(d) {
  wlistData = d;
  const by = {need: [], run: [], fail: [], done: []};
  for (const t of d.tasks) by[wgroupOf(t)].push(t);
  for (const b of document.querySelectorAll('#wfilt button')) {
    const n = WFILTERS[b.dataset.f].reduce((a, g) => a + by[g].length, 0);
    b.querySelector('small').textContent = n ? String(n) : '';
    b.setAttribute('aria-selected', String(b.dataset.f === wfilter));
    b.classList.toggle('on', b.dataset.f === wfilter);
  }
  const list = $('wtasks'); list.textContent = '';
  if (!d.tasks.length) { list.append(h('div', {class: 'empty'}, h('b', {text: 'Noch keine Aufträge'}), 'Beschreibe oben, was sich ändern soll.')); return; }
  let shown = 0;
  for (const [key, name] of WGROUPS) {
    const items = by[key];
    if (!items.length || !WFILTERS[wfilter].includes(key)) continue;
    shown += items.length;
    const head = h('h3', {}, name, h('small', {text: String(items.length)}));
    const rows = h('div', {class: 'list'}, items.map((t) => wrow(t, d.preview)));
    if (key === 'done' && wfilter !== 'erledigt') {
      const det = h('details', {class: 'wgroup wdone', 'data-g': key}, h('summary', {}, head), rows);
      det.open = wdoneOpen;
      det.addEventListener('toggle', () => { wdoneOpen = det.open; });
      list.append(det);
    } else list.append(h('section', {class: 'wgroup', 'data-g': key}, head, rows));
  }
  if (!shown) list.append(h('div', {class: 'empty'}, h('b', {text: 'Nichts in diesem Filter'}), 'Wähle oben einen anderen Filter.'));
}
for (const b of document.querySelectorAll('#wfilt button')) b.onclick = () => {
  wfilter = b.dataset.f; localStorage.setItem('owui.wfilter', wfilter);
  if (wlistData) wrenderList(wlistData);
};
// Auftrag als eigene Ansicht; Adresse #werkstatt/<id> (Zurück-Taste, Neu laden)
function wclose() {
  wsel = null; if (wes) { wes.close(); wes = null; }
  $('wdetail').closest('.werk').classList.remove('detail-open');
  $('wdetail').textContent = '';
}
function wopen(id) {
  id = String(id);
  if (location.hash !== '#werkstatt/' + id) history.pushState(null, '', '#werkstatt/' + id);
  if (wsel !== id) { wdiff = null; wtab = 'gespraech'; wdraft = ''; window.scrollTo(0, 0); }
  wsel = id; if (wes) wes.close();
  $('wdetail').closest('.werk').classList.add('detail-open');
  wes = new EventSource('/api/werkstatt/tasks/' + id + '/events');  // Browser schickt die Hub-Anmeldung mit
  const refresh = () => { clearTimeout(wtimer); wtimer = setTimeout(wload, 300); };
  wes.addEventListener('task', refresh); wes.addEventListener('line', refresh);
  wload();
}
function parseDiff(text) {   // einfacher Unified-Diff-Leser: Dateien mit Zeilen
  const files = []; let f = null;
  for (const line of text.replace(/\n$/, '').split('\n')) {
    if (line.startsWith('diff --git')) { f = {path: line.split(' b/').pop(), lines: [], add: 0, del: 0}; files.push(f); continue; }
    if (line.startsWith('+++ ')) {   // auch Diffs ohne „diff --git“-Kopf: neue Datei ab „+++ b/…“
      const p = line.slice(4).replace(/^b\//, '');
      if (!f || f.lines.length) { f = {path: p, lines: [], add: 0, del: 0}; files.push(f); } else if (p !== '/dev/null') f.path = p;
      continue;
    }
    if (!f || line.startsWith('index ') || line.startsWith('--- ') || line.startsWith('new file') || line.startsWith('deleted file')) continue;
    f.lines.push(line);
    if (line[0] === '+') f.add++; else if (line[0] === '-') f.del++;
  }
  return files;
}
function renderDiff(text) {
  const files = parseDiff(text);
  if (!files.length) return h('div', {class: 'empty', text: 'Keine Änderungen.'});
  return h('div', {class: 'diff'}, files.map((f, i) => h('details', {open: i < 3},
    h('summary', {}, h('span', {text: f.path}), h('span', {class: 'n'}, h('i', {text: '+' + f.add}), ' ', h('em', {text: '−' + f.del}))),
    h('pre', {}, f.lines.map((l) => h('span', {class: l[0] === '+' ? 'a' : l[0] === '-' ? 'd' : l.startsWith('@@') ? 'h' : '', text: l || ' '}))))));
}
// Fortschritt: an welchem Schritt steht der Auftrag, ist er dort gescheitert?
const WSTEPS = ['Auftrag', 'Agent', 'Prüfungen', 'Bereit', 'Übernommen'];
function wstep(t) {
  const failedCheck = (t.checks || []).some((x) => !x.ok);
  if (t.phase === 'plan') return t.state === 'geplant' ? [1, 'now'] : t.state === 'fehlgeschlagen' ? [1, 'err'] : t.state === 'verworfen' ? [-1, ''] : [t.state === 'wartet' ? 0 : 1, ''];
  return {wartet: [0, ''], arbeitet: [1, ''], 'prüft': [2, ''], bereit: [3, 'done'], 'übernimmt': [4, ''], 'übernommen': [4, 'done'],
    fehlgeschlagen: [failedCheck ? 2 : 1, 'err'], verworfen: [-1, '']}[t.state] || [0, ''];
}
const RUNNING = ['wartet', 'arbeitet', 'prüft', 'übernimmt'];
// Verlauf als Gespräch: Auftrag und Nachbesserungen als Blasen, Agentenschritte dazwischen gruppiert
function wthread(t) {
  const items = [{who: 'me', text: t.text || t.title}];
  let steps = [];
  const flush = () => { if (steps.length) items.push({who: 'steps', steps}); steps = []; };
  for (const raw of t.log || []) {
    const line = typeof raw === 'string' ? raw : raw.text;
    if (line === 'Aufgabe angelegt' || line === 'Aufgabe angelegt (erst planen)') continue;
    if (line.startsWith('Planänderung: ')) { flush(); items.push({who: 'me', label: 'Planänderung', text: line.slice(14)}); continue; }
    if (line === 'Plan freigegeben' && t.plan) { flush(); items.push({who: 'plan', text: t.plan}); continue; }
    if (line.startsWith('Nachbessern: ')) { flush(); items.push({who: 'me', text: line.slice(13)}); continue; }
    steps.push(line);
  }
  flush();
  if (t.summary) items.push({who: 'agent', label: t.phase === 'plan' ? 'Agent · Plan – noch nichts geändert' : 'Agent · Zusammenfassung', text: t.summary});
  return items;
}
let wtab = 'gespraech', wdraft = '';
function wshow(t) {
  const el = $('wdetail');
  const box = el.querySelector('.thread');
  const atBottom = !box || box.scrollTop + box.clientHeight >= box.scrollHeight - 12;
  const ta = el.querySelector('.composer textarea');
  const hadFocus = ta && document.activeElement === ta;
  if (ta) wdraft = ta.value;
  el.textContent = '';
  const act = (path, body, msg) => async () => { try { await api('/api/werkstatt/' + path, {method: 'POST', body: body || {}}); if (msg) toast(msg); wload(); return true; } catch (e) { toast(e.message, true); return false; } };
  const a = t.actions || [];
  const actions = h('div', {class: 'wd-actions'});
  if (a.includes('approve')) actions.append(h('button', {class: 'btn primary', text: 'Plan umsetzen', onclick: act(`tasks/${t.id}/approve`, null, 'Plan freigegeben – der Agent setzt ihn um.')}));
  if (a.includes('accept')) actions.append(h('button', {class: 'btn primary', text: 'Übernehmen', onclick: async () => {
    if (await ask({title: 'Änderung übernehmen?', text: 'Die Änderung geht nach main, bekommt eine neue Version und wird als signiertes Update fürs Gerät gebaut.', ok: 'Übernehmen'}))
      act(`tasks/${t.id}/accept`, null, 'Wird übernommen – Update folgt per OTA.')();
  }}));
  if (t.preview) actions.append(h('a', {class: 'btn', href: 'vorschau/', target: '_blank', text: 'Vorschau öffnen'}));
  if (a.includes('abort')) actions.append(h('button', {class: 'btn danger', text: 'Abbrechen', onclick: act(`tasks/${t.id}/abort`, null, 'Wird abgebrochen.')}));
  if (a.includes('revert')) actions.append(h('button', {class: 'btn', text: 'Zurücknehmen', onclick: async () => {
    if (await ask({title: 'Änderung zurücknehmen?', text: 'Ein neuer Auftrag nimmt sie mit git revert zurück und durchläuft wieder alle Prüfungen.', ok: 'Zurücknehmen'})) act(`revert/${t.id}`, null, 'Rücknahme angelegt.')();
  }}));
  if (a.includes('discard')) actions.append(h('button', {class: 'btn ghost', text: 'Verwerfen', onclick: async () => {
    if (await ask({title: 'Auftrag verwerfen?', text: 'Der Zweig wird gelöscht.', ok: 'Verwerfen', danger: true})) act(`tasks/${t.id}/discard`)();
  }}));

  // Kopf: Titel, Status, Fortschritt, Aktionen
  const [cur, how] = wstep(t);
  el.append(h('div', {class: 'wd-head'},
    h('button', {class: 'btn sm ghost wback', text: '← Aufträge', onclick: () => { location.hash = '#werkstatt'; }}),
    h('h2', {text: '#' + t.id + ' ' + t.title}), wpill(t.state)),
    h('ol', {class: 'wsteps' + (cur < 0 ? ' off' : '')}, WSTEPS.map((name, i) => h('li', {
      class: i < cur || (i === cur && how === 'done') ? 'done' : i === cur ? (how === 'err' ? 'err' : 'now') : '', text: name}))),
    actions.childNodes.length ? actions : null);
  if (t.state === 'fehlgeschlagen' && t.env_error)
    el.append(h('div', {class: 'note warn wd-note env-error'}, h('b', {text: 'Umgebungsfehler – liegt nicht am Auftrag. '}),
      'Die Prüfung scheitert auch auf dem unveränderten Stand, deshalb wurde der Agent nicht losgeschickt. ',
      'Die Werkstatt selbst (Image/Container) braucht eine Korrektur; danach mit „Nachbessern“ (z. B. „erneut prüfen“) weiter. ',
      h('span', {class: 'muted', text: t.detail})));
  else if (t.state === 'fehlgeschlagen' && t.detail)
    el.append(h('div', {class: 'note err wd-note'}, h('b', {text: 'Nicht geschafft: '}), t.detail));
  else if (t.detail && !RUNNING.includes(t.state))
    el.append(h('p', {class: 'muted small wd-detail', text: t.detail + (t.version ? ' · Version ' + t.version : '')}));
  if (t.tests_changed) el.append(h('div', {class: 'note warn wd-note'}, h('b', {text: 'Tests geändert'}), ' – der Agent hat Tests oder Prüfskripte angefasst. Bitte die Änderungen genau ansehen.'));

  // Reiter
  const nfail = (t.checks || []).filter((x) => !x.ok).length;
  const tabs = [['gespraech', 'Gespräch'], ['aenderungen', 'Änderungen' + (t.files_total ? ' · ' + t.files_total : '')],
    ['pruefungen', 'Prüfungen' + ((t.checks || []).length ? (nfail ? ' · ' + nfail + ' ✕' : ' · ✓') : '')]];
  if (!tabs.some(([k]) => k === wtab)) wtab = 'gespraech';
  const pane = h('div', {class: 'wd-pane'});
  el.append(h('div', {class: 'seg wd-tabs', role: 'tablist'}, tabs.map(([k, label]) => h('button', {role: 'tab', 'aria-selected': String(k === wtab), text: label,
    onclick: () => { wtab = k; wshow(wlast); }}))), pane);

  if (wtab === 'gespraech') {
    const thread = h('div', {class: 'thread'});
    const items = wthread(t);
    items.forEach((it, i) => {
      if (it.who === 'me') thread.append(h('div', {class: 'bubble me'}, h('span', {class: 'who', text: it.label || (i ? 'Nachbesserung' : 'Auftrag')}), h('p', {text: it.text})));
      else if (it.who === 'agent') thread.append(h('div', {class: 'bubble agent' + (t.phase === 'plan' ? ' plan' : '')}, h('span', {class: 'who', text: it.label}), h('p', {text: it.text})));
      else if (it.who === 'plan') thread.append(h('details', {class: 'bubble agent plan'}, h('summary', {class: 'who', text: 'Freigegebener Plan'}), h('p', {text: it.text})));
      else {
        const last = i === items.length - 1 || (i === items.length - 2 && items[i + 1].who === 'agent');
        const live = last && RUNNING.includes(t.state);
        const bad = (x) => /fehlgeschlagen|Fehler|Zeitlimit/.test(x);
        thread.append(h('details', {class: 'steps-box' + (live ? ' live' : ''), open: live},
          h('summary', {}, h('span', {class: 'spin', 'aria-hidden': 'true'}),
            h('b', {text: live ? 'Agent arbeitet' : 'Agent'}), h('span', {class: 'muted', text: ' · ' + it.steps.length + (it.steps.length === 1 ? ' Schritt' : ' Schritte')}),
            h('span', {class: 'lastline', text: it.steps[it.steps.length - 1]})),
          h('ul', {}, it.steps.map((x) => h('li', {class: bad(x) ? 'bad' : /bestanden|geschafft/.test(x) ? 'good' : '', text: x})))));
      }
    });
    if (RUNNING.includes(t.state) && items[items.length - 1].who === 'me')
      thread.append(h('div', {class: 'steps-box live'}, h('div', {class: 'summary-like'}, h('span', {class: 'spin'}), h('b', {text: t.state === 'wartet' ? 'Wartet auf den Agenten …' : 'Agent liest sich ein …'}))));
    pane.append(thread);
    if (a.includes('message')) {
      const input = h('textarea', {class: 'input', rows: 2, placeholder: t.state === 'geplant' ? 'Plan ändern: was soll anders sein? …' : 'Antworten oder nachbessern …', value: wdraft,
        oninput: (e) => { wdraft = e.target.value; },
        onkeydown: (e) => { if (e.key === 'Enter' && (e.ctrlKey || e.metaKey)) { e.preventDefault(); send(); } }});
      const send = async () => {
        const x = input.value.trim(); if (!x) { input.focus(); return; }
        if (await act(`tasks/${t.id}/message`, {text: x}, t.state === 'geplant' ? 'Änderungswunsch gesendet – neuer Plan folgt.' : 'Nachbesserung gesendet.')()) { wdraft = ''; input.value = ''; }
      };
      const quick = t.state === 'geplant'
        ? ['Kleiner anfangen, nur das Nötigste', 'Ohne neue Abhängigkeiten', 'Mit Test']
        : t.state === 'fehlgeschlagen'
        ? ['mach weiter', 'Behebe die fehlgeschlagene Prüfung', 'Fasse den Auftrag kleiner und mach nur das Nötigste']
        : ['Kürzer und einfacher', 'Füge einen Test hinzu', 'Erkläre, was du geändert hast'];
      pane.append(h('div', {class: 'composer'},
        h('div', {class: 'chips'}, quick.map((q) => h('button', {class: 'chip', type: 'button', text: q, onclick: () => { input.value = q; wdraft = q; input.focus(); }}))),
        h('div', {class: 'row'}, input, h('button', {class: 'btn primary', text: 'Senden', onclick: send}))));
      if (hadFocus) setTimeout(() => { input.focus(); input.setSelectionRange(input.value.length, input.value.length); });
    }
    if (atBottom) requestAnimationFrame(() => { thread.scrollTop = thread.scrollHeight; });
  } else if (wtab === 'aenderungen') {
    if (!t.files || !t.files.length) pane.append(h('div', {class: 'empty'}, h('b', {text: 'Noch keine Änderungen'}), RUNNING.includes(t.state) ? 'Der Agent arbeitet noch.' : 'Der Agent hat nichts geändert.'));
    else {
      const max = Math.max(1, ...t.files.map((f) => f.add + f.del));
      const diffBox = h('div', {class: 'wd-diff'});
      pane.append(h('p', {class: 'muted small', text: `${t.files_total} Dateien · +${t.add} −${t.del} – Datei anklicken, um zu ihr zu springen.`}),
        h('div', {class: 'files'}, t.files.map((f) => h('button', {type: 'button', title: f.path, onclick: () => {
          const d = [...diffBox.querySelectorAll('details')].find((x) => x.dataset.path === f.path);
          if (d) { d.open = true; d.scrollIntoView({behavior: 'smooth', block: 'start'}); }
        }},
          h('code', {text: f.path}),
          h('span', {class: 'n'}, h('i', {text: '+' + f.add}), ' ', h('em', {text: '−' + f.del})),
          h('span', {class: 'bar'}, h('i', {style: `width:${100 * f.add / max}%`}), h('em', {style: `width:${100 * f.del / max}%`}))))),
        diffBox);
      const fill = () => { diffBox.textContent = ''; diffBox.append(renderDiff(wdiff)); };
      if (wdiff != null) fill();
      else {
        diffBox.append(h('p', {class: 'muted small', text: 'Diff wird geladen …'}));
        api(`/api/werkstatt/tasks/${t.id}/diff`).then((d) => { wdiff = d; if (wsel === t.id) fill(); }).catch((e) => { diffBox.textContent = e.message; });
      }
    }
  } else {
    if (!(t.checks || []).length) pane.append(h('div', {class: 'empty'}, h('b', {text: 'Noch nicht geprüft'}), 'Nach der Arbeit des Agenten laufen Host-Tests, WebAssembly-Build und Gerät-Test.'));
    else pane.append(h('ol', {class: 'checklist'}, t.checks.map((x) => h('li', {class: x.ok ? 'ok' : 'err'},
      h('span', {class: 'mark', text: x.ok ? '✓' : '✕'}), h('b', {text: x.stage}), h('span', {class: 'muted', text: x.secs + ' s'})))));
    if (t.check_log) pane.append(h('details', {class: 'card-sub', open: nfail > 0}, h('summary', {text: 'Ausgabe der Prüfung'}), h('pre', {class: 'log', text: t.check_log})));
  }
  wlast = t;
}
async function wsubmit() {
  const text = $('wtext').value.trim(); if (!text) { $('wtext').focus(); return; }
  $('wgo').disabled = true;
  try { const t = await api('/api/werkstatt/tasks', {method: 'POST', body: $('wplan').checked ? {text, plan: true} : {text}}); $('wtext').value = ''; toast($('wplan').checked ? 'Auftrag angenommen – erst kommt ein Plan.' : 'Auftrag angenommen.'); wopen(t.id); }
  catch (e) { toast(e.message, true); }
  $('wgo').disabled = false;
}
$('wgo').onclick = wsubmit;
$('wtext').addEventListener('keydown', (e) => { if (e.key === 'Enter' && (e.ctrlKey || e.metaKey)) { e.preventDefault(); wsubmit(); } });

// ---------------------------------------------------------------- Mitteilungen
const IB_KIND = {automation: 'Automation', channel: 'Kanal', inbox: 'Posteingang', hub: 'Hub'};
let ibdata = null;
async function ibload() {
  try { ibdata = await api('/api/inbox'); } catch (e) { $('ib_state').textContent = e.message; return; }
  const s = ibdata.settings;
  $('ib_who').hidden = !(ME && ME.accounts);
  $('ib_who').textContent = ibdata.personal ? 'Deine eigenen Mitteilungen, abgerufen mit deinem OpenWebUI-Zugang. Andere Personen im Hub sehen sie nicht.'
    : 'Mitteilungen des Hub-Zugangs (OWUI_API_KEY), für Geräte ohne Konto. Deine eigenen siehst du nach der Anmeldung mit deinem OpenWebUI-Konto.';
  $('ib_auto').checked = s.automations; $('ib_inbox').checked = s.inbox; $('ib_chan').checked = s.channels;
  $('ib_qf').value = s.quiet_from || ''; $('ib_qt').value = s.quiet_to || '';
  const sel = new Set(s.channel_ids);
  $('ib_channels').replaceChildren(...(ibdata.channels.length ? ibdata.channels.map((c) =>
    h('label', {class: 'switch small'}, h('input', {type: 'checkbox', value: c.id, checked: sel.has(c.id)}),
      (c.type === 'dm' ? '✉ ' : '#') + c.name)) : [h('span', {class: 'muted small', text: 'Keine Kanäle gefunden (in OpenWebUI unter Admin → Einstellungen → Allgemein einschalten).'})]));
  $('ib_state').textContent = (ibdata.last_poll ? 'Zuletzt abgerufen ' + ago(ibdata.last_poll) + ' · alle ' + ibdata.poll_s + ' s' : 'Noch nicht abgerufen')
    + (ibdata.error ? ' · ' + ibdata.error : '');
  $('ib_list').replaceChildren(...(ibdata.items.length ? ibdata.items.map((i) => h('div', {class: 'item'},
    h('div', {class: 'main'}, h('div', {class: 'title', text: i.title}),
      h('div', {class: 'meta clamp1', text: [IB_KIND[i.kind], i.from, ago(i.at), i.read ? 'gelesen' : 'neu'].filter(Boolean).join(' · ')}),
      i.text ? h('div', {class: 'meta clamp1', text: i.text}) : null))) : [h('p', {class: 'muted small', text: 'Noch keine Mitteilungen.'})]));
}
$('ib_save').onclick = async () => {
  const body = {automations: $('ib_auto').checked, inbox: $('ib_inbox').checked, channels: $('ib_chan').checked,
    channel_ids: [...$('ib_channels').querySelectorAll('input:checked')].map((i) => i.value),
    quiet_from: $('ib_qf').value, quiet_to: $('ib_qt').value};
  try { await api('/api/inbox/settings', {method: 'PUT', body}); toast('Gespeichert. Neue Kanäle zählen ab jetzt.'); } catch (e) { toast(e.message, true); }
  ibload();
};
$('ib_poll').onclick = async () => {
  try { const r = await api('/api/inbox/poll', {method: 'POST'}); toast(r.new ? r.new + ' neue Mitteilung(en).' : 'Nichts Neues.'); } catch (e) { toast(e.message, true); }
  ibload();
};
$('ib_clear').onclick = async () => {
  if (!await ask({title: 'Mitteilungen leeren?', text: 'Die Liste im Hub und am Gerät wird geleert. In OpenWebUI bleibt alles.', ok: 'Leeren', danger: true})) return;
  try { await api('/api/inbox', {method: 'DELETE'}); } catch (e) { toast(e.message, true); }
  ibload();
};

// ---------------------------------------------------------------- Start
loaders.uebersicht = () => { rload(); bload(); owuiTile(); wstatus().then((ok) => ok && wload()); };
loaders.geraet = () => { rload(); };
loaders['geraet/schnellstart'] = () => { if (!qloaded) qload(); };
loaders.inhalte = () => { bload(); };
loaders['inhalte/foto'] = photoQr;
loaders['inhalte/mitteilungen'] = ibload;
$('wcheck').onclick = wcheck;
$('wllmbtn').onclick = () => wllmshow($('wllm').hidden);
$('wllm').onsubmit = wllmsave;
$('wllm-reset').onclick = wllmreset;
$('wllm-load').onclick = wllmmodels;
loaders.werkstatt = () => {
  if (!wllmcfg) wllmload(false);
  const id = location.hash.slice(1).split('/')[1];
  if (id) { if (wsel !== id) wopen(id); else wload(); }
  else { if (wsel) wclose(); wload(); }
};
loaders.einrichtung = () => { pload(); };
loaders.system = () => { secload(); cstload(); fwload(); bakload(); autoload(); };
// ---------------------------------------------------------------- Zustand: OpenWebUI, Hub-Schlüssel, Zugänge der Konten
async function cstload() {
  let d;
  try { d = await api('/api/status'); } catch (e) { $('cst').hidden = true; return; }
  $('cst').hidden = false;
  const box = $('cst-list'); box.textContent = '';
  const row = (title, kind, pill, meta) => box.append(h('div', {class: 'item'},
    h('div', {class: 'main'}, h('div', {class: 'title', text: title}), meta && h('div', {class: 'meta', text: meta})),
    h('span', {class: 'pill ' + kind, text: pill})));
  row('OpenWebUI', d.reachable ? 'ok' : 'err', d.reachable ? 'erreichbar' : 'nicht erreichbar',
    (d.owui_url || 'OWUI_URL fehlt') + (d.owui_version ? ' · Version ' + d.owui_version : '') + (d.error ? ' · ' + d.error : ''));
  row('API-Schlüssel des Hubs', d.api_key_valid ? 'ok' : 'warn', d.api_key_valid ? 'gilt' : 'fehlt oder ungültig',
      d.models != null ? d.models + ' Modelle' : 'OWUI_API_KEY – für ältere Geräte und den Mitteilungs-Feed des Hubs');
  if (d.accounts) {
    const a = d.accounts;
    row('Zugänge der Konten', a.access_bad.length ? 'err' : 'ok', a.access_bad.length ? a.access_bad.length + ' ungültig' : 'in Ordnung',
      a.with_access + ' von ' + a.users + ' Konten mit Zugang' + (a.access_bad.length ? ' · ungültig: ' + a.access_bad.join(', ') : ''));
  }
  if (d.backup && d.backup.enabled)
    row('Automatische Sicherung', d.backup.error ? 'err' : d.backup.last ? 'ok' : '', d.backup.error ? 'Fehler' : d.backup.last ? 'in Ordnung' : 'noch keine',
      d.backup.last ? 'zuletzt ' + ago(d.backup.last) + (d.backup.error ? ' · ' + d.backup.error : '') : 'die erste läuft kurz nach dem Start');
  if (d.firmware && d.firmware.auto && d.firmware.error)
    row('Firmware holen', 'warn', 'Fehler', d.firmware.error);
  if (d.inbox && d.inbox.last_poll)
    row('Mitteilungen des Hubs', d.inbox.error ? 'warn' : 'ok', d.inbox.error ? 'Fehler' : 'läuft', 'zuletzt abgefragt ' + ago(d.inbox.last_poll) + (d.inbox.error ? ' · ' + d.inbox.error : ''));
}
$('cst-reload').onclick = cstload;
// ---------------------------------------------------------------- Firmware: aus dem Release geholt, Stand der Geräte
async function fwload() {
  let d;
  try { d = await api('/api/firmware'); } catch (e) { $('fw').hidden = true; return; }
  $('fw').hidden = false;
  const box = $('fw-list'); box.textContent = '';
  const row = (title, kind, pill, meta) => box.append(h('div', {class: 'item'},
    h('div', {class: 'main'}, h('div', {class: 'title', text: title}), meta && h('div', {class: 'meta', text: meta})),
    pill && h('span', {class: 'pill ' + kind, text: pill})));
  const st = d.state || {}, l = d.latest;
  const warn = [];
  if (!d.auto) warn.push('Automatisches Holen ist aus (OWUI_INK_FIRMWARE_AUTO=0).');
  if (!d.writable) warn.push('Das Firmware-Verzeichnis ' + d.dir + ' ist schreibgeschützt – der Hub kann nichts ablegen.');
  if (l && !l.signed) warn.push('Die Firmware ist nicht signiert, Geräte nehmen sie nicht übers Netz an. Abhilfe: Secret OTA_SIGNING_KEY in Gitea anlegen und den öffentlichen Schlüssel in firmware/ota_signing_key.pub eintragen (docs/updates.md → Einrichtung). Geräte ohne eingebauten Schlüssel nehmen gar keine Updates übers Netz an – sie einmal mit dem Web-Flasher flashen.');
  if (st.release && st.release_has_firmware === false) warn.push('Das Release ' + st.release + ' hat keine Firmware-Dateien. Der Firmware-Bau der CI ist wohl fehlgeschlagen.');
  $('fw-warn').hidden = !warn.length; $('fw-warn').textContent = warn.join(' ');
  row('Im Hub', l ? 'ok' : 'warn', l ? 'Version ' + l.version : 'keine',
    l ? (l.signed ? 'signiert' : 'unsigniert') + ' · ' + Math.round(l.size / 1024) + ' KB' + (d.flash ? ' · für den Web-Flasher bereit' : '') : 'Noch keine Firmware abgelegt.');
  if (st.last_check)
    row('Letzter Abruf', st.error ? 'err' : 'ok', st.error ? 'Fehler' : 'in Ordnung',
      ago(st.last_check) + (st.release ? ' · neuestes Release ' + st.release : '') + (st.error ? ' · ' + st.error : ''));
  for (const dev of d.devices)
    row(dev.name || dev.id, dev.update && dev.update.failed ? 'err' : dev.current ? 'ok' : 'warn',
      dev.update && dev.update.failed ? 'Update fehlgeschlagen' : dev.version ? (dev.current ? 'aktuell' : 'Update ausstehend') : 'unbekannt',
      (dev.version ? 'Version ' + dev.version : 'meldet keine Version') + (dev.at ? ' · zuletzt ' + ago(dev.at) : '') +
      (dev.update && dev.update.failed ? ' · ' + updFailText(dev.update) : dev.update && dev.update.from ? ' · aktualisiert von ' + dev.update.from : ''));
}
$('fw-fetch').onclick = async () => {
  $('fw-fetch').disabled = true;
  try { const st = await api('/api/firmware/fetch', {method: 'POST'}); toast(st.error ? st.error : st.fetched ? 'Firmware ' + st.fetched + ' geholt.' : 'Firmware ist aktuell.', !!st.error); }
  catch (e) { toast(e.message, true); }
  finally { $('fw-fetch').disabled = false; fwload(); }
};
// ---------------------------------------------------------------- Sicherung
$('bak-books').onchange = () => { $('bak-get').href = 'api/backup?books=' + ($('bak-books').checked ? 1 : 0); };
$('bak-put').onclick = () => $('bak-file').click();
$('bak-file').onchange = async () => {
  const f = $('bak-file').files[0]; $('bak-file').value = '';
  if (!f) return;
  if (!await ask({title: 'Sicherung einspielen?', text: 'Dateien aus „' + f.name + '“ ersetzen die gleichnamigen im Hub (Konten, Geräte, Einstellungen, Mitteilungen, Bücher). Was nicht in der Sicherung steckt, bleibt.', ok: 'Einspielen', danger: true})) return;
  $('bak-msg').textContent = 'Spiele ein …'; $('bak-put').disabled = true;
  try {
    const r = await api('/api/backup', {method: 'POST', body: f, headers: {'Content-Type': 'application/zip'}});
    $('bak-msg').textContent = r.files + ' Dateien eingespielt' + (r.version ? ' (Sicherung von Version ' + r.version + ')' : '') + '.' +
      (r.access_kept ? '' : ' Die gespeicherten OpenWebUI-Zugänge passen nicht zu diesem Hub: jede Person richtet ihren Zugang unter „Konto“ neu ein.');
    toast('Sicherung eingespielt.');
  } catch (e) { $('bak-msg').textContent = e.message; }
  finally { $('bak-put').disabled = false; }
};
async function bakload() {
  let d;
  try { d = await api('/api/backup/auto'); } catch (e) { $('bak-auto').hidden = true; return; }
  $('bak-auto').hidden = false;
  $('bak-auto-info').textContent = d.enabled
    ? 'Einmal am Tag im Datenordner unter backups/, die letzten ' + d.keep + ' bleiben' + (d.books ? ', mit Büchern.' : ', ohne Bücher (OWUI_INK_BACKUP_BOOKS=1 nimmt sie mit).')
    : 'Ausgeschaltet (OWUI_INK_AUTO_BACKUP=0).';
  const box = $('bak-auto-list'); box.textContent = '';
  if (d.state && d.state.error) box.append(h('div', {class: 'note warn', text: 'Letzte Sicherung fehlgeschlagen: ' + d.state.error}));
  for (const f of d.files)
    box.append(h('div', {class: 'item'}, h('div', {class: 'main'}, h('div', {class: 'title', text: f.name}),
      h('div', {class: 'meta', text: Math.max(1, Math.round(f.size / 1024)) + ' KB · ' + ago(f.at)})),
      h('a', {class: 'btn sm', href: 'api/backup/auto/' + encodeURIComponent(f.name), download: f.name, text: 'Herunterladen'})));
  if (d.enabled && !d.files.length) box.append(h('div', {class: 'empty', text: 'Noch keine – die erste entsteht kurz nach dem Start des Hubs.'}));
}
// ---------------------------------------------------------------- Konten (Admins): Personen und Protokoll
const ACCESS = {api_key: 'API-Schlüssel', key: 'API-Schlüssel', paste: 'eigener API-Schlüssel', token: 'Anmelde-Token', create: 'neuer API-Schlüssel'};
async function acload() {
  const box = $('ac-list');
  let d;
  try { d = await api('/api/accounts'); } catch (e) { box.replaceChildren(h('div', {class: 'empty', text: e.message})); return; }
  box.textContent = '';
  if (!d.users.length) box.append(h('div', {class: 'empty', text: 'Noch niemand hat sich angemeldet.'}));
  for (const u of d.users) {
    const acc = !u.access ? ['', 'kein Zugang'] : u.access_bad ? ['err', 'ungültig'] : u.access_renew ? ['warn', 'läuft ab'] : ['ok', 'Zugang gilt'];
    const meta = [u.email, u.role === 'admin' ? 'Admin' : 'Person', (ACCESS[u.access] || u.access || 'ohne OpenWebUI-Zugang') + (u.access_bad_why ? ' (' + u.access_bad_why + ')' : ''),
      u.devices + (u.devices === 1 ? ' Gerät' : ' Geräte'), u.sessions + (u.sessions === 1 ? ' Anmeldung' : ' Anmeldungen'),
      u.last_login ? 'zuletzt angemeldet ' + ago(u.last_login) : ''].filter(Boolean).join(' · ');
    const end = h('button', {class: 'btn sm', text: 'Abmelden erzwingen', disabled: !u.sessions});
    const drop = h('button', {class: 'btn sm danger', text: 'Zugang entfernen', disabled: !u.access});
    const who = u.name || u.email;
    end.onclick = async () => {
      if (!await ask({title: who + ' überall abmelden?', text: 'Beendet alle ' + u.sessions + ' Anmeldungen im Hub (auch deine eigene, falls es dein Konto ist). Gekoppelte Geräte bleiben gekoppelt.', ok: 'Abmelden', danger: true})) return;
      try { const r = await api('/api/accounts/' + encodeURIComponent(u.id) + '/sessions', {method: 'DELETE'}); toast(r.ended + ' Anmeldungen beendet.'); acload(); }
      catch (e) { toast(e.message, true); }
    };
    drop.onclick = async () => {
      if (!await ask({title: 'Zugang von ' + who + ' entfernen?', text: 'Der Hub vergisst den hinterlegten OpenWebUI-Zugang. Die Geräte dieser Person können dann nichts mehr fragen, bis sie unter „Konto“ einen neuen Zugang einträgt.', ok: 'Entfernen', danger: true})) return;
      try { await api('/api/accounts/' + encodeURIComponent(u.id) + '/access', {method: 'DELETE'}); toast('Zugang entfernt.'); acload(); }
      catch (e) { toast(e.message, true); }
    };
    box.append(h('div', {class: 'item'},
      h('div', {class: 'main'}, h('div', {class: 'title', text: who}), h('div', {class: 'meta', text: meta})),
      h('span', {class: 'pill ' + acc[0], text: acc[1]}), h('div', {class: 'row', style: 'gap:6px'}, end, drop)));
  }
}
$('ac-reload').onclick = acload;
const AUDIT = {
  'login': 'Anmeldung', 'login-failed': 'Anmeldung fehlgeschlagen', 'login-refused': 'Anmeldung abgelehnt', 'mfa-failed': 'Zwei-Faktor-Code falsch',
  'access-set': 'Zugang eingetragen', 'access-removed': 'Zugang entfernt', 'access-invalid': 'Zugang ungültig', 'sessions-ended': 'Abgemeldet',
  'paired': 'Gerät gekoppelt', 'unpaired': 'Gerät entkoppelt', 'device-adopted': 'Gerät zugeordnet', 'ip-blocked': 'Adresse gesperrt',
  'ip-unblocked': 'Adresse entsperrt', 'backup': 'Sicherung heruntergeladen', 'restore': 'Sicherung eingespielt',
};
let auLimit = 100, auTimer = null;
async function auload() {
  const box = $('au-list');
  let d;
  try { d = await api('/api/audit?limit=' + auLimit + '&q=' + encodeURIComponent($('au-q').value)); }
  catch (e) { box.replaceChildren(h('div', {class: 'empty', text: e.message})); return; }
  box.textContent = '';
  if (!d.entries.length) box.append(h('div', {class: 'empty', text: 'Keine Einträge.'}));
  for (const e of d.entries) {
    const bits = [];
    if (e.user) bits.push(e.user_name || e.user);
    if (e.email) bits.push(e.email);
    if (e.device) bits.push('Gerät ' + (e.name || e.device_name || e.device));
    if (e.ip) bits.push(e.ip);
    if (e.reason) bits.push(e.reason);
    if (e.why) bits.push(e.why);
    if (e.kind) bits.push(ACCESS[e.kind] || e.kind);
    if (e.count != null) bits.push(e.count + ' Anmeldungen');
    if (e.files != null) bits.push(e.files + ' Dateien');
    if (e.mfa) bits.push('mit Zwei-Faktor');
    if (e.by) bits.push('durch ' + (e.by_name || e.by));
    const bad = /failed|refused|blocked|invalid/.test(e.what);
    box.append(h('div', {class: 'item'}, h('div', {class: 'main'},
      h('div', {class: 'title', text: AUDIT[e.what] || e.what}), h('div', {class: 'meta', text: bits.join(' · ')})),
      h('span', {class: 'pill' + (bad ? ' warn' : ''), text: new Date(e.at * 1000).toLocaleString('de-DE', {dateStyle: 'short', timeStyle: 'short'})})));
  }
  $('au-more').hidden = d.entries.length < auLimit || auLimit >= 500;
}
$('au-q').oninput = () => { clearTimeout(auTimer); auTimer = setTimeout(() => { auLimit = 100; auload(); }, 300); };
$('au-more').onclick = () => { auLimit = Math.min(500, auLimit + 200); auload(); };
loaders['konten/personen'] = acload;
loaders['konten/protokoll'] = auload;
// ---------------------------------------------------------------- Gesperrte Adressen (nach Fehlanmeldungen)
const REASONS = {'Hub-Passwort': 'falsches Hub-Passwort', 'OpenWebUI-Anmeldung': 'falsche Anmeldung', 'Kopplungscode': 'falsche Kopplungscodes', 'MFA-Code': 'falsche Zwei-Faktor-Codes'};
async function secload() {
  let d;
  try { d = await api('/api/security/blocked'); } catch (e) { $('sec').hidden = true; return; }
  $('sec').hidden = false;
  $('sec-info').textContent = `Nach ${d.max_fails} Fehlanmeldungen in 15 Minuten wird die Adresse für ${d.minutes} Minuten gesperrt. Gekoppelte Geräte und angemeldete Sitzungen laufen weiter.`;
  $('sec-me').textContent = 'Deine Adresse: ' + d.your_ip;
  const box = $('sec-list'); box.textContent = '';
  const fmt = (t) => new Date(t * 1000).toLocaleTimeString('de-DE', {hour: '2-digit', minute: '2-digit'});
  for (const e of d.blocked)
    box.append(h('div', {class: 'item'},
      h('div', {class: 'main'}, h('div', {class: 'title', text: e.ip}),
        h('div', {class: 'meta', text: (REASONS[e.reason] || e.reason) + ' · gesperrt um ' + fmt(e.since) + ' bis ' + fmt(e.until)})),
      h('button', {class: 'btn sm', text: 'Freigeben', onclick: async () => {
        await api('/api/security/blocked/' + encodeURIComponent(e.ip), {method: 'DELETE'}).then(() => toast(e.ip + ' freigegeben'), (x) => toast(x.message, true));
        secload();
      }})));
  if (!d.blocked.length) box.append(h('div', {class: 'empty'}, 'Keine Adresse gesperrt.'));
}
$('sec-reload').onclick = secload;
// ---------------------------------------------------------------- Konten: Anmeldung, Zugang, Geräte koppeln
function showLogin(cancel = false) {
  $('login').hidden = false; $('l-err').hidden = true; $('l-cancel').hidden = !cancel; mfaMode(false);
  setTimeout(() => $('l-email').focus(), 0);
}
let mfaId = '';
function mfaMode(on) {
  mfaId = on || ''; $('l-mfa').hidden = !on; $('l-step1').hidden = !!on;
  for (const id of ['l-email', 'l-pass']) $(id).required = !on;
  $('l-code').required = !!on; $('l-code').value = '';
  $('l-go').textContent = on ? 'Bestätigen' : 'Anmelden';
  if (on) setTimeout(() => $('l-code').focus(), 0);
}
$('l-rec').onchange = () => {
  const rec = $('l-rec').checked;
  $('l-code-label').textContent = rec ? 'Wiederherstellungscode' : 'Code aus der App';
  $('l-code').inputMode = rec ? 'text' : 'numeric';
};
$('login-form').onsubmit = async (e) => {
  e.preventDefault();
  $('l-go').disabled = true; $('l-err').hidden = true;
  try {
    const r = mfaId
      ? await api('/api/auth/mfa', {method: 'POST', body: {mfa_id: mfaId, code: $('l-code').value, recovery: $('l-rec').checked}})
      : await api('/api/auth/login', {method: 'POST', body: {email: $('l-email').value, password: $('l-pass').value}});
    $('l-pass').value = '';
    if (r.mfa) { mfaMode(r.mfa_id); return; }
    mfaMode(false); $('login').hidden = true; boot();
  } catch (err) {
    if (err.data && err.data.restart || err.status === 410) mfaMode(false);
    $('l-err').hidden = false; $('l-err').textContent = err.message || 'Anmeldung fehlgeschlagen.';
  }
  finally { $('l-go').disabled = false; }
};
$('l-cancel').onclick = () => { $('login').hidden = true; };
$('k-signin').onclick = () => showLogin(true);
$('k-logout').onclick = async () => { await api('/api/auth/logout', {method: 'POST'}).catch(() => {}); location.reload(); };
function kshow() {
  const basic = !!(ME && ME.accounts && !ME.user && ME.via === 'basic');
  $('k-basic').hidden = !basic; $('k-mine').hidden = basic; $('k-logout').hidden = basic;
  if (basic) $('k-who').textContent = 'Nicht mit einem OpenWebUI-Konto angemeldet.';
  if (!ME || !ME.user) return;
  const u = ME.user;
  $('k-who').textContent = 'Angemeldet als ' + (u.name || u.email) + ' (' + u.email + ')' + (ME.admin ? ' · Admin' : '') + '.';
  const until = u.access_expires ? new Date(u.access_expires * 1000).toLocaleDateString('de-DE', {dateStyle: 'medium'}) : '';
  if (!u.access) setPill($('k-acc-pill'), 'warn', 'fehlt');
  else if (u.access === 'token') setPill($('k-acc-pill'), u.access_renew ? 'warn' : 'ok', u.access_renew ? 'läuft bald ab' : 'Anmeldung bis ' + until);
  else setPill($('k-acc-pill'), 'ok', 'API-Schlüssel');
  $('k-drop').hidden = !u.access; $('k-check').hidden = !u.access;
  if (u.access_bad) setPill($('k-acc-pill'), 'err', 'gilt nicht mehr');
  const bad = u.access_bad ? 'Dein OpenWebUI-Zugang gilt nicht mehr' + (u.access_bad_why ? ' (' + u.access_bad_why + ')' : '') +
    '. Deine Geräte erreichen OpenWebUI erst wieder, wenn du ihn hier neu einrichtest.' : '';
  $('k-bad').hidden = !bad; $('k-bad').textContent = bad;
  $('o-acc-bad').hidden = !bad; $('o-acc-bad').textContent = bad && bad + ' → Konto';
  const box = $('k-devs'); box.textContent = '';
  for (const dev of ME.devices || [])
    box.append(h('div', {class: 'item'},
      h('div', {class: 'main'}, h('div', {class: 'title', text: dev.name}), h('div', {class: 'meta', text: 'gekoppelt ' + new Date(dev.created * 1000).toLocaleString('de-DE', {dateStyle: 'medium', timeStyle: 'short'})})),
      h('button', {class: 'btn sm', text: 'Umbenennen', onclick: async () => {
        const name = await ask({title: 'Gerät umbenennen', ok: 'Speichern', line: {value: dev.name, placeholder: 'z. B. Küche'}});
        if (!name || name === dev.name) return;
        await api('/api/devices/' + dev.id, {method: 'PATCH', body: {name}}).then(() => toast('Umbenannt.'), (e) => toast(e.message, true)); kload();
      }}),
      h('button', {class: 'btn sm danger', text: 'Entfernen', onclick: async () => {
        if (!await ask({title: 'Gerät entfernen?', text: '„' + dev.name + '“ kommt dann sofort nicht mehr an OpenWebUI, Bücher und Einstellungen. Zum erneuten Koppeln am Gerät wieder „Mit Hub koppeln“ wählen.', ok: 'Entfernen', danger: true})) return;
        await api('/api/devices/' + dev.id, {method: 'DELETE'}).catch((e) => toast(e.message, true)); kload();
      }})));
  if (!(ME.devices || []).length) box.append(h('div', {class: 'empty'}, 'Noch kein Gerät gekoppelt.'));
}
async function kload() { try { ME = await api('/api/me'); kshow(); devlist(); ksess(); } catch (e) { /* abgemeldet */ } }
async function ksess() {   // Anmeldungen im Hub (nur mit Konto-Sitzung)
  if (!ME || ME.via !== 'session') return;
  let list;
  try { list = (await api('/api/me/sessions')).sessions; } catch (e) { return; }
  const box = $('k-sess'); box.textContent = '';
  for (const s of list)
    box.append(h('div', {class: 'item'},
      h('div', {class: 'main'}, h('div', {class: 'title', text: (s.ua || 'Unbekannter Browser') + (s.current ? ' · dieses Fenster' : '')}),
        h('div', {class: 'meta', text: (s.ip ? s.ip + ' · ' : '') + 'angemeldet ' + ago(s.created) + ' · zuletzt aktiv ' + ago(s.seen)})),
      !s.current && h('button', {class: 'btn sm', text: 'Abmelden', onclick: async () => {
        await api('/api/me/sessions/' + s.id, {method: 'DELETE'}).catch((e) => toast(e.message, true)); ksess();
      }})));
  $('k-sess-others').disabled = list.length < 2;
}
$('k-sess-others').onclick = async () => {
  if (!await ask({title: 'Überall sonst abmelden?', text: 'Alle anderen Browser müssen sich neu anmelden. Deine Geräte bleiben gekoppelt.', ok: 'Abmelden'})) return;
  try { const r = await api('/api/me/sessions/others', {method: 'DELETE'}); toast(r.ended === 1 ? '1 Anmeldung beendet.' : r.ended + ' Anmeldungen beendet.'); }
  catch (e) { toast(e.message, true); }
  ksess();
};
$('k-check').onclick = async () => {
  $('k-check').disabled = true;
  try {
    const r = await api('/api/me/check'); ME.user = r.user; kshow();
    const msg = {ok: 'Zugang gilt – OpenWebUI nimmt ihn an.', bad: 'OpenWebUI nimmt den Zugang nicht mehr an. Bitte neu einrichten.',
      unreachable: 'OpenWebUI ist gerade nicht erreichbar.', none: 'Noch kein Zugang eingerichtet.'}[r.status] || 'OpenWebUI antwortet mit Fehler ' + r.code + '.';
    toast(msg, r.status !== 'ok');
  } catch (e) { toast(e.message, true); }
  finally { $('k-check').disabled = false; }
};
async function kaccess(body, msg) {
  try { const r = await api('/api/me/access', {method: 'POST', body}); ME.user = r.user; kshow(); toast(msg); return true; }
  catch (e) { toast(e.message || 'Hat nicht geklappt.', true); return false; }
}
$('k-create').onclick = async () => {
  if (!await ask({title: 'API-Schlüssel anlegen?', text: 'OpenWebUI erzeugt einen neuen API-Schlüssel für dein Konto. Hast du dort schon einen, wird er ersetzt – Programme, die ihn nutzen, brauchen dann den neuen. Der neue bleibt verschlüsselt im Hub.', ok: 'Anlegen'})) return;
  kaccess({mode: 'create'}, 'Zugang angelegt. Deine Geräte nutzen ihn ab sofort.');
};
$('k-token').onclick = () => kaccess({mode: 'token'}, 'Zugang über deine Anmeldung eingerichtet.');
$('k-paste-show').onclick = () => { $('k-paste').hidden = !$('k-paste').hidden; if (!$('k-paste').hidden) $('k-key').focus(); };
$('k-paste-go').onclick = async () => {
  // bei einem Fehler bleibt das Feld offen, damit man den Schlüssel korrigieren kann
  if (await kaccess({mode: 'paste', api_key: $('k-key').value}, 'Schlüssel geprüft und gespeichert.')) { $('k-key').value = ''; $('k-paste').hidden = true; }
};
$('k-drop').onclick = async () => {
  if (!await ask({title: 'Zugang entfernen?', text: 'Deine Geräte kommen dann nicht mehr an OpenWebUI, bis du wieder einen Zugang einrichtest. In OpenWebUI bleibt dein Schlüssel bestehen.', ok: 'Entfernen', danger: true})) return;
  try { ME.user = (await api('/api/me/access', {method: 'DELETE'})).user; kshow(); } catch (e) { toast(e.message, true); }
};
$('k-code').oninput = () => {
  const v = $('k-code').value.toUpperCase().replace(/[^A-Z0-9]/g, '').slice(0, 8);
  $('k-code').value = v.length > 4 ? v.slice(0, 4) + '-' + v.slice(4) : v;
};
$('k-pair').onclick = async () => {
  $('k-pair').disabled = true;
  try {
    const r = await api('/api/pair/approve', {method: 'POST', body: {code: $('k-code').value, name: $('k-name').value}});
    $('k-code').value = ''; $('k-name').value = '';
    $('k-pair-msg').textContent = '„' + r.name + '“ ist gekoppelt. Das Gerät meldet sich gleich.';
    setTimeout(kload, 4000);
  } catch (e) { $('k-pair-msg').textContent = e.message || 'Koppeln fehlgeschlagen.'; }
  finally { $('k-pair').disabled = false; }
};
loaders.konto = kload;

async function boot() {
  try { ME = await api('/api/me'); }
  catch (e) { if (e.status === 401) { ME = {accounts: true}; showLogin(); return; } ME = null; }
  const user = ME && ME.user, admin = !ME || ME.admin;
  document.querySelector('#nav a[data-s="konto"]').hidden = !(user || (ME && ME.accounts && ME.via === 'basic'));
  for (const s of ['einrichtung', 'system']) document.querySelector(`#nav a[data-s="${s}"]`).hidden = !admin;
  document.querySelector('#nav a[data-s="konten"]').hidden = !(admin && ME && ME.accounts);
  // Mit Konten koppelt man unter „Konto“; die alte Einrichtung verwaltet nur noch ältere Geräte
  if (ME && ME.accounts) {
    document.querySelector('#nav a[data-s="einrichtung"] span').textContent = 'Ältere Geräte';
    document.querySelector('#s-einrichtung h1').textContent = 'Ältere Geräte';
  }
  // Verwaltung nur für Admins (der Hub prüft das ohnehin); Mitteilungen hat jede Person selbst
  for (const b of document.querySelectorAll('[data-t="schnellstart"]')) b.hidden = !admin;
  if (!admin) $('o-werk-tile').hidden = true;
  kshow();
  if (!admin) fetch('/health').then((r) => r.json()).then((d) => { $('hubver').textContent = 'Hub ' + d.version; }).catch(() => {});
  check();
  mload().then(rload);
  devlist();
  (admin ? wstatus() : Promise.resolve(false)).then(route);
}
boot();
document.addEventListener('visibilitychange', () => { if (!document.hidden && loaders[current]) loaders[current](); });
