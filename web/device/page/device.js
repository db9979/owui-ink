// SPDX-License-Identifier: MIT
// Seite des virtuellen Geräts: Plattform für die WebAssembly-Firmware (HTTP, Audio, Display, Speicher)
// und die Szenario-Regler. Die Gesprächslogik selbst läuft unverändert im C++-Kern.
(() => {
  'use strict';
  const W = 684, H = 1216;
  const HTTP = {None: 0, Connect: 1, Timeout: 2, Tls: 3, Io: 4};
  const KEY = {Talk: 0, Home: 1, Prev: 2, Next: 3, VolUp: 4, VolDown: 5, Power: 6};
  const $ = (id) => document.getElementById(id);
  let M = null;  // Emscripten-Modul
  // Unter /vorschau/ läuft der geprüfte Stand eines Werkstatt-Auftrags: deutlich kennzeichnen
  if (location.pathname.includes('/vorschau') && $('preview-badge')) $('preview-badge').hidden = false;

  // ------------------------------------------------------------------ Display (16 Graustufen)
  const canvas = $('screen');
  const ctx = canvas.getContext('2d');
  const img = ctx.createImageData(W, H);
  const LUT = new Uint8Array(256);
  for (let i = 0; i < 256; i++) LUT[i] = Math.round(i * 15 / 255) * 17;
  const refreshes = [0, 0, 0];

  function present(heap, fb, stride, x, y, w, h, mode) {
    const d = img.data;
    for (let row = y; row < y + h; row++) {
      let src = fb + row * stride + x, dst = (row * W + x) * 4;
      for (let col = 0; col < w; col++, src++, dst += 4) {
        const v = LUT[heap[src]];
        d[dst] = d[dst + 1] = d[dst + 2] = v;
        d[dst + 3] = 255;
      }
    }
    ctx.putImageData(img, 0, 0, x, y, w, h);
    refreshes[mode]++;
    if (mode === 2) {  // Vollrefresh: E-Ink blinkt einmal schwarz/weiß
      const f = $('flash');
      f.classList.remove('go'); void f.offsetWidth; f.classList.add('go');
    }
    scheduleMetrics();
  }

  // ------------------------------------------------------------------ Szenarien für Anfragen
  const scenario = {fault: '', delay: 0};
  const pending = new Map();  // id → AbortController

  function call(fn, ...args) { if (M) M['_' + fn](...args); }
  function head(id, status, ctype) { if (pending.has(id)) M.ccall('owui_http_head', null, ['number', 'number', 'string'], [id, status, ctype || '']); }
  function data(id, bytes) {
    if (!pending.has(id) || !bytes.length) return;
    const p = M._malloc(bytes.length);
    M.HEAPU8.set(bytes, p);
    M._owui_http_data(id, p, bytes.length);
    M._free(p);
  }
  function done(id, err) {
    if (!pending.has(id)) return;
    pending.delete(id);
    M._owui_http_done(id, err);
  }
  const enc = new TextEncoder();
  function fake(id, status, ctype, body) {
    setTimeout(() => { head(id, status, ctype); data(id, enc.encode(body)); done(id, HTTP.None); }, 150);
  }

  const owuiBase = new URL('../api/device/owui', location.href).href;
  const hubApi = new URL('../api/', location.href).href;  // Bücher, Foto vom Handy
  async function httpSend(id, method, url, headerText, body) {
    const ac = new AbortController();
    pending.set(id, ac);
    const headers = {'X-OWUI-Ink': '1'};
    for (const line of headerText.split('\n')) {
      const i = line.indexOf(': ');
      if (i > 0 && line.slice(0, i).toLowerCase() !== 'authorization') headers[line.slice(0, i)] = line.slice(i + 2);
    }
    // Fehler-Szenarien (wie eine echte, falsch eingerichtete Instanz)
    const f = scenario.fault;
    if (f === 'unreachable') { setTimeout(() => done(id, HTTP.Connect), 800); return; }
    if (f === 'badkey') return fake(id, 401, 'application/json', '{"detail":"Invalid API key"}');
    if (f === 'notowui') return fake(id, 200, 'text/html', '<!doctype html><title>Router</title>');
    if (f === 'nostt' && url.endsWith('/audio/transcriptions')) return fake(id, 404, 'application/json', '{"detail":"Not Found"}');
    if (f === 'notts' && url.endsWith('/audio/speech')) return fake(id, 500, 'application/json', '{"detail":"TTS nicht eingerichtet"}');
    // Bilder fremder Seiten holt der Hub (CORS) und wandelt sie dabei in Graustufen-PNG um (auch WebP)
    if (method === 'GET' && /^https?:/.test(url) && !url.startsWith(owuiBase) && !url.startsWith(hubApi))
      url = new URL('../api/device/image?url=' + encodeURIComponent(url), location.href).href;
    if (scenario.delay) await new Promise((r) => setTimeout(r, scenario.delay));
    if (!pending.has(id)) return;
    try {
      const res = await fetch(url, {method, headers, body: method === 'GET' ? undefined : body, signal: ac.signal, cache: 'no-store'});
      const hubError = res.headers.get('x-owui-ink-error');
      if (hubError) { showBanner(hubError, await res.text()); return done(id, HTTP.Connect); }
      head(id, res.status, res.headers.get('content-type') || '');
      const reader = res.body.getReader();
      for (;;) {
        const {value, done: end} = await reader.read();
        if (end) break;
        data(id, value);
      }
      done(id, HTTP.None);
    } catch (e) {
      if (e.name !== 'AbortError') done(id, HTTP.Io);
    }
  }
  function httpCancel(id) {
    const ac = pending.get(id);
    pending.delete(id);
    if (ac) ac.abort();
  }

  // ------------------------------------------------------------------ Audio
  let actx = null;
  let master = null, volume = 0.6;
  function audioCtx() {
    if (!actx) {
      actx = new (window.AudioContext || window.webkitAudioContext)();
      master = actx.createGain();  // Lautstärke des Geräts (Vol+/−, Einstellungen)
      master.gain.value = volume * volume;
      master.connect(actx.destination);
    }
    if (actx.state === 'suspended') actx.resume();
    return actx;
  }
  function setVolume(v) {
    volume = Math.max(0, Math.min(100, v)) / 100;
    if (master) master.gain.value = volume * volume;  // ungefähr gehörrichtig
  }
  const playQueue = [];
  let playing = null, decoding = 0;
  function audioEnqueue(bytes) {
    decoding++;
    // Reihenfolge sichern: Platz in der Warteschlange sofort belegen, Dekodieren läuft asynchron
    const slot = {buffer: null, ready: false};
    playQueue.push(slot);
    audioCtx().decodeAudioData(bytes.buffer.slice(0)).then((b) => { slot.buffer = b; }, () => {})
      .finally(() => { slot.ready = true; decoding--; pump(); });
  }
  function pump() {
    if (playing) return;
    while (playQueue.length && playQueue[0].ready && !playQueue[0].buffer) playQueue.shift();  // nicht dekodierbar
    if (!playQueue.length) { if (!decoding) call('owui_audio_idle'); return; }
    if (!playQueue[0].ready) return;
    const src = audioCtx().createBufferSource();
    src.buffer = playQueue.shift().buffer;
    src.connect(master);
    src.onended = () => { if (playing === src) { playing = null; pump(); } };
    playing = src;
    src.start();
  }
  function audioStop() {
    playQueue.length = 0;
    if (playing) { const p = playing; playing = null; try { p.stop(); } catch (e) {} }
  }
  const audioBusy = () => !!playing || playQueue.length > 0 || decoding > 0;
  const audioPending = () => (playing ? 1 : 0) + playQueue.length;  // Clips, die noch nicht zu Ende sind

  // Mikrofon: Stream bleibt nach der Freigabe offen, damit die Aufnahme ohne Verzögerung startet
  let micStream = null, micNode = null, recording = false, chunks = [], preroll = [], micRate = 48000, wav = new Uint8Array(0);
  async function micEnable() {
    if (micStream) return true;
    try {
      micStream = await navigator.mediaDevices.getUserMedia({audio: {channelCount: 1, echoCancellation: true, noiseSuppression: true, autoGainControl: true}});
      const c = audioCtx();
      micRate = c.sampleRate;
      const srcNode = c.createMediaStreamSource(micStream);
      micNode = c.createScriptProcessor(4096, 1, 1);
      micNode.onaudioprocess = (e) => {
        const d = new Float32Array(e.inputBuffer.getChannelData(0));
        if (recording) { chunks.push(d); return; }
        // Vorlauf: die letzten ~0,35 s vor dem Drücken mitnehmen, damit der Wortanfang nicht fehlt
        preroll.push(d);
        let n = 0;
        for (const p of preroll) n += p.length;
        while (preroll.length > 1 && n - preroll[0].length >= micRate * 0.35) n -= preroll.shift().length;
      };
      srcNode.connect(micNode);
      micNode.connect(c.destination);  // nötig, damit der Knoten läuft (gibt Stille aus)
      $('micstate').textContent = 'bereit';
      $('mic').hidden = true;
      return true;
    } catch (e) {
      $('micstate').textContent = 'nicht erlaubt';
      return false;
    }
  }
  function micStart() {
    chunks = [];
    if (preroll.length) {
      // nur das Ende des Vorlaufs (0,35 s)
      let n = 0;
      for (const p of preroll) n += p.length;
      const keep = Math.floor(micRate * 0.35);
      const all = new Float32Array(n);
      let o = 0;
      for (const p of preroll) { all.set(p, o); o += p.length; }
      chunks.push(all.subarray(Math.max(0, n - keep)));
      preroll = [];
    }
    recording = true;
    if (!micStream) micEnable();
  }
  function micStop() {
    recording = false;
    wav = encodeWav(chunks, micRate);
    chunks = [];
    return wav.length;
  }
  const micTake = () => wav;
  function encodeWav(parts, rate) {
    let n = 0;
    for (const p of parts) n += p.length;
    if (!n) return new Uint8Array(0);
    const all = new Float32Array(n);
    let o = 0;
    for (const p of parts) { all.set(p, o); o += p.length; }
    const out = Math.floor(n * 16000 / rate);
    const buf = new ArrayBuffer(44 + out * 2), v = new DataView(buf);
    const str = (off, s) => { for (let i = 0; i < s.length; i++) v.setUint8(off + i, s.charCodeAt(i)); };
    str(0, 'RIFF'); v.setUint32(4, 36 + out * 2, true); str(8, 'WAVE'); str(12, 'fmt ');
    v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true);
    v.setUint32(24, 16000, true); v.setUint32(28, 32000, true); v.setUint16(32, 2, true); v.setUint16(34, 16, true);
    str(36, 'data'); v.setUint32(40, out * 2, true);
    const sample = resampler(all, rate);
    for (let i = 0; i < out; i++) {
      const s = Math.max(-1, Math.min(1, sample(i)));
      v.setInt16(44 + i * 2, s < 0 ? s * 0x8000 : s * 0x7fff, true);
    }
    return new Uint8Array(buf);
  }
  // 48/44,1 kHz → 16 kHz mit Tiefpass (gefensterter Sinc, 7 kHz), sonst entstehen Rückfaltungen,
  // die Whisper als Rauschen hört. Gefiltert wird nur an den gebrauchten Stellen.
  function resampler(x, rate) {
    if (rate === 16000) return (i) => x[i] || 0;
    const taps = 63, half = (taps - 1) / 2, fc = 7000 / rate, h = new Float32Array(taps);
    let sum = 0;
    for (let k = 0; k < taps; k++) {
      const t = k - half;
      const sinc = t === 0 ? 2 * fc : Math.sin(2 * Math.PI * fc * t) / (Math.PI * t);
      h[k] = sinc * (0.54 - 0.46 * Math.cos(2 * Math.PI * k / (taps - 1)));  // Hamming
      sum += h[k];
    }
    for (let k = 0; k < taps; k++) h[k] /= sum;
    const at = (j) => {
      let acc = 0;
      for (let k = 0; k < taps; k++) {
        const q = j + k - half;
        if (q >= 0 && q < x.length) acc += x[q] * h[k];
      }
      return acc;
    };
    return (i) => {
      const pos = i * rate / 16000, j = Math.floor(pos), f = pos - j;
      return f < 1e-6 ? at(j) : at(j) * (1 - f) + at(j + 1) * f;
    };
  }

  // ------------------------------------------------------------------ Sonstiges
  function haptic() {
    const h = $('haptic');
    h.classList.remove('go'); void h.offsetWidth; h.classList.add('go');
    if (navigator.vibrate) navigator.vibrate(20);
  }
  const PREFIX = 'owui-ink-device:';
  const storageGet = (k) => localStorage.getItem(PREFIX + k);
  const storageSet = (k, v) => localStorage.setItem(PREFIX + k, v);

  function showBanner(kind, text) {
    const b = $('banner');
    let msg = text;
    try { msg = JSON.parse(text).detail || text; } catch (e) {}
    b.textContent = msg;
    b.hidden = false;
  }

  // ------------------------------------------------------------------ Messwerte
  let metricsTimer = 0;
  function scheduleMetrics() { if (!metricsTimer) metricsTimer = setTimeout(updateMetrics, 200); }
  const STATE = {Idle: 'Bereit', Listening: 'Hört zu', Transcribing: 'Versteht', Thinking: 'Denkt nach', Answering: 'Antwortet', Error: 'Fehler'};
  const LINK = ['kein Netz', 'WLAN', '4G'];
  const ms = (v) => (v < 0 ? '–' : (v / 1000).toLocaleString('de-DE', {minimumFractionDigits: 2, maximumFractionDigits: 2}) + ' s');
  function state() { return M ? JSON.parse(M.UTF8ToString(M._owui_state_json())) : {}; }
  function updateMetrics() {
    metricsTimer = 0;
    if (!M) return;
    const s = state();
    $('m-state').textContent = (STATE[s.state] || s.state) + (s.error ? ' – ' + s.error.text : '');
    $('m-model').textContent = s.model || '–';
    if (typeof s.speech === 'boolean') $('speech').checked = s.speech;  // am Gerät umgeschaltet
    if (typeof s.web_search === 'boolean') $('websearch').checked = s.web_search;
    const dl = s.lang === 'en' ? 1 : s.lang === 'de' ? 0 : null;
    if (dl !== null && dl !== lang) { lang = dl; setLangButtons(); sendClock(true); }  // in den Einstellungen gewechselt
    if (typeof s.volume === 'number') $('m-vol').textContent = s.volume + ' %';
    $('m-link').textContent = LINK[s.link] || '–';
    $('m-tr').textContent = ms(s.latency.transcript);
    $('m-ft').textContent = ms(s.latency.first_token);
    $('m-fa').textContent = ms(s.latency.first_audio);
    $('m-data').textContent = (s.data_month / 1024).toLocaleString('de-DE', {maximumFractionDigits: 1}) + ' KB';
    $('m-ref').textContent = refreshes.join(' / ');
  }

  // ------------------------------------------------------------------ Bedienung
  function pos(e) {
    const r = canvas.getBoundingClientRect();
    return [Math.round((e.clientX - r.left) * W / r.width), Math.round((e.clientY - r.top) * H / r.height)];
  }
  canvas.addEventListener('pointerdown', (e) => { audioCtx(); canvas.setPointerCapture(e.pointerId); const [x, y] = pos(e); call('owui_touch', x, y, 1); });
  canvas.addEventListener('pointermove', (e) => { if (e.buttons) { const [x, y] = pos(e); call('owui_touch', x, y, 1); } });
  const up = (e) => { const [x, y] = pos(e); call('owui_touch', x, y, 0); };
  canvas.addEventListener('pointerup', up);
  canvas.addEventListener('pointercancel', up);

  function key(k, pressed) {
    if (pressed) audioCtx();
    if (poweredOff) {  // ausgeschaltet: nur POWER schaltet wieder ein
      if (pressed && k === KEY.Power) restart();
      return;
    }
    call('owui_key', k, pressed ? 1 : 0);
  }

  // ------------------------------------------------------------------ Licht, Standby, Aus
  // Frontlight: ohne Licht wirkt E-Ink-Papier leicht grau; mit Licht heller und je nach Lichtfarbe getönt
  let poweredOff = false;
  function setFrontlight(level, warmth) {
    const l = Math.max(0, Math.min(100, level)) / 100, w = Math.max(0, Math.min(100, warmth)) / 100;
    canvas.style.filter = `brightness(${(0.9 + 0.1 * l).toFixed(3)})`;
    const mix = (a, b) => Math.round(a + (b - a) * w);
    const light = $('light');
    light.style.background = `rgb(${mix(205, 255)},${mix(225, 196)},${mix(255, 140)})`;
    light.style.opacity = (0.22 * l).toFixed(3);
    $('m-light').textContent = level > 0 ? `${level} % · Farbe ${warmth} %` : 'aus';
  }
  function setStandby(on) {
    $('devstate').textContent = on ? 'Standby – eine Taste oder den Bildschirm drücken weckt das Gerät' : '';
  }
  function powerOff() {
    poweredOff = true;
    audioStop();
    $('devstate').textContent = 'Ausgeschaltet – POWER drücken zum Einschalten';
    $('screen-wrap').classList.add('off');
  }
  function restart() {
    // nicht aus einem Ereignis der Firmware heraus neu starten (die Oberfläche würde sich selbst löschen)
    setTimeout(() => {
      poweredOff = false;
      $('screen-wrap').classList.remove('off');
      $('devstate').textContent = '';
      $('banner').hidden = true;
      call('owui_restart', lang); sendClock(true); sendPower(); sendNet();
    }, 0);
  }
  document.querySelectorAll('.hw').forEach((b) => {
    const k = Number(b.dataset.key);
    b.addEventListener('pointerdown', () => key(k, true));
    b.addEventListener('pointerup', () => key(k, false));
    b.addEventListener('pointerleave', (e) => { if (e.buttons) key(k, false); });
  });
  const talk = $('talk');
  let talking = false;
  function setTalk(on) {
    if (on === talking) return;
    talking = on;
    talk.classList.toggle('down', on);
    key(KEY.Talk, on);
  }
  talk.addEventListener('pointerdown', (e) => { talk.setPointerCapture(e.pointerId); setTalk(true); });
  talk.addEventListener('pointerup', () => setTalk(false));
  talk.addEventListener('pointercancel', () => setTalk(false));
  // Tasten der echten Tastatur: Drücken und Loslassen werden weitergegeben, damit Halten wirkt
  const HOLD = {PageDown: KEY.Next, ArrowDown: KEY.Next, ArrowRight: KEY.Next, PageUp: KEY.Prev, ArrowUp: KEY.Prev,
                ArrowLeft: KEY.Prev, Escape: KEY.Home, Equal: KEY.VolUp, NumpadAdd: KEY.VolUp, Minus: KEY.VolDown,
                NumpadSubtract: KEY.VolDown, KeyP: KEY.Power};
  const typing = (e) => ['INPUT', 'SELECT', 'TEXTAREA'].includes(e.target.tagName) && e.target.type !== 'checkbox';
  document.addEventListener('keydown', (e) => {
    if (typing(e)) return;
    // Bildschirmtastatur offen: echte Tastatur tippt mit (Enter sendet)
    if (M && !e.ctrlKey && !e.metaKey && !e.altKey) {
      let done = 0;
      if (e.key === 'Enter') done = M._owui_kb_submit();
      else if (e.key === 'Backspace') done = M._owui_kb_back();
      else if (e.key.length === 1) done = M.ccall('owui_kb_input', 'number', ['string'], [e.key]);
      if (done) { e.preventDefault(); return; }
    }
    if (e.repeat) { if (e.code === 'Space') e.preventDefault(); return; }
    if (e.code === 'Space') { e.preventDefault(); setTalk(true); }
    else if (HOLD[e.code] !== undefined) { e.preventDefault(); key(HOLD[e.code], true); }
  });
  document.addEventListener('keyup', (e) => {
    if (typing(e)) return;
    if (e.code === 'Space') { e.preventDefault(); setTalk(false); }
    else if (HOLD[e.code] !== undefined) { e.preventDefault(); key(HOLD[e.code], false); }
  });
  window.addEventListener('blur', () => setTalk(false));

  // Szenario-Regler
  // Gleicher Schlüssel wie die Firmware (Einstellungen → Sprache): "de"/"en", ältere Seiten speicherten 0/1
  const parseLang = (v) => (v === 'en' || v === '1' ? 1 : v === 'de' || v === '0' ? 0 : null);
  let lang = parseLang(storageGet('lang')) ?? (navigator.language.startsWith('de') ? 0 : 1);
  function setLangButtons() { document.querySelectorAll('#lang button').forEach((b) => b.classList.toggle('on', Number(b.dataset.v) === lang)); }
  document.querySelectorAll('#lang button').forEach((b) => b.addEventListener('click', () => {
    lang = Number(b.dataset.v); storageSet('lang', lang ? 'en' : 'de'); setLangButtons();
    call('owui_restart', lang); sendClock(true); sendPower(); sendNet();
  }));
  $('mic').addEventListener('click', () => { audioCtx(); micEnable(); });
  $('speech').checked = storageGet('speech') !== '0';
  $('websearch').checked = storageGet('web_search') === '1';
  $('speech').addEventListener('change', (e) => call('owui_set_speech', e.target.checked ? 1 : 0));
  $('websearch').addEventListener('change', (e) => call('owui_set_web_search', e.target.checked ? 1 : 0));
  $('show-setup').addEventListener('click', () => call('owui_show', 5));
  $('restart').addEventListener('click', () => { $('banner').hidden = true; call('owui_restart', lang); sendClock(true); sendPower(); sendNet(); });
  function sendPower() {
    const b = Number($('battery').value), dock = $('dock').checked;
    $('battery-v').textContent = b + ' %';
    call('owui_set_power', b, dock ? 1 : 0, dock ? 1 : 0);
  }
  $('battery').addEventListener('input', sendPower);
  $('dock').addEventListener('change', sendPower);
  function sendNet() {
    call('owui_set_network', $('wifi').checked ? 1 : 0, $('wifi-bad').checked ? 0 : 1, $('cell').checked ? 1 : 0, 1);
    scheduleMetrics();
  }
  ['wifi', 'wifi-bad', 'cell'].forEach((id) => $(id).addEventListener('change', sendNet));
  $('saver').addEventListener('change', (e) => call('owui_set_data_saver', Number(e.target.value)));
  $('delay').addEventListener('change', (e) => { scenario.delay = Number(e.target.value); });
  $('fault').addEventListener('change', (e) => { scenario.fault = e.target.value; });

  // Uhr
  let lastClock = '';
  function sendClock(force) {
    const now = new Date();
    const loc = lang === 0 ? 'de-DE' : 'en-US';
    const t = now.toLocaleTimeString('de-DE', {hour: '2-digit', minute: '2-digit'});
    const d = now.toLocaleDateString(loc, {weekday: 'long', day: 'numeric', month: 'long'});
    if (!force && t === lastClock) return;
    lastClock = t;
    M.ccall('owui_set_clock', null, ['string', 'string'], [t, d]);
  }

  // ------------------------------------------------------------------ Start
  const dev = {httpSend, httpCancel, audioEnqueue, audioStop, audioBusy, audioPending, micStart, micStop, micTake, haptic, present,
               storageGet, storageSet, changed: scheduleMetrics, setVolume, setFrontlight, setStandby, powerOff, restart};

  // Schnellstart-Kacheln aus dem Hub übernehmen (beim Start und wenn die Seite wieder sichtbar wird)
  async function syncQuick() {
    try {
      const d = await (await fetch('../api/device/quick', {cache: 'no-store'})).json();
      if (M) M.ccall('owui_set_quick', null, ['string'], [d.actions ? JSON.stringify({actions: d.actions}) : '']);
    } catch (e) { /* älterer Hub: Gerät behält seine Kacheln */ }
  }
  // Abgleich mit dem Hub: Einstellungen aus der Ferne übernehmen, Stand melden, gelöschte Wörter vergessen
  let syncing = false;
  async function syncHub() {
    if (!M || syncing) return;
    syncing = true;
    try {
      const st = await (await fetch('../api/device/settings', {cache: 'no-store'})).json();
      if (st.settings) M.ccall('owui_hub_settings', 'number', ['string'], [JSON.stringify(st)]);
      const report = M.ccall('owui_device_report', 'string', [], []);
      const r = await fetch('../api/device/report', {method: 'POST', headers: {'Content-Type': 'application/json', 'X-OWUI-Ink': '1'}, body: report});
      if (r.ok) {
        const f = await r.json();
        if ((f.forget && f.forget.length) || f.forget_all) M.ccall('owui_forget_words', null, ['string'], [JSON.stringify(f)]);
        if (f.snapshot) {   // im Hub angefordert: Bild des Bildschirms schicken
          const png = await new Promise((ok) => canvas.toBlob(ok, 'image/png'));
          if (png) await fetch('../api/device/snapshot', {method: 'POST', headers: {'Content-Type': 'image/png', 'X-OWUI-Ink': '1'}, body: png});
        }
      }
    } catch (e) { /* älterer Hub: kein Abgleich */ }
    syncing = false;
  }
  document.addEventListener('visibilitychange', () => { if (!document.hidden) { syncQuick(); syncHub(); } });

  window.owuiBoot = async () => {
    setLangButtons();
    try {
      const cfg = await (await fetch('../api/device/config', {cache: 'no-store'})).json();
      if (!cfg.configured) showBanner('', 'Im Hub ist noch keine OpenWebUI eingerichtet: im Stack OWUI_URL und OWUI_API_KEY setzen. Das Gerät zeigt bis dahin „Instanz nicht erreichbar“.');
      else if (!cfg.password_set && cfg.public_warning) showBanner('', cfg.public_warning);
    } catch (e) { /* Hub ohne Gerät-API – Fehler zeigt das Gerät selbst */ }
    M = await window.createOwuiDevice({dev, print: console.log, printErr: console.warn});
    M.dev = dev;
    M.ccall('owui_init', null, ['string', 'number'], [owuiBase, lang]);
    sendClock(true); sendPower(); sendNet();
    call('owui_set_data_saver', Number($('saver').value));
    await syncQuick();
    await syncHub();
    setInterval(() => sendClock(false), 1000);
    setInterval(syncHub, 15000);
    window.owuiDevice = {state, refreshes, submit: (t) => M.ccall('owui_submit_text', null, ['string'], [t]),
                         show: (n) => call('owui_show', n),
                         chooseWord: (i) => call('owui_kb_choose', i),
                         openSources: () => call('owui_open_sources'), syncHub,
                         searchChats: (q) => M.ccall('owui_search_chats', null, ['string'], [q]),
                         pinChat: (id) => M.ccall('owui_pin_chat', null, ['string'], [id]),
                         deleteChat: (id) => M.ccall('owui_delete_chat', null, ['string'], [id]),
                         advanceClock: (sec) => call('owui_advance_clock', sec),
                         edgeTouch: (x, y) => call('owui_edge_touch', x, y),
                         audioTest: (kind) => M.ccall('owui_audio_test', 'number', ['number'], [kind]),
                         saveNote: (t) => M.ccall('owui_save_note', null, ['string'], [t]),
                         openReader: () => M.ccall('owui_open_reader', 'number', [], []),
                         findText: (t) => {  // Mitte eines Texts auf dem Bildschirm (Gerätepixel) oder null
                           const r = M.ccall('owui_find_text', 'number', ['string'], [t]);
                           return r < 0 ? null : {x: Math.floor(r / 65536), y: r % 65536};
                         }};  // für Tests
    document.body.dataset.ready = '1';
  };
})();
