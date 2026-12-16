// Web-Flasher: OWUI Ink per USB (Web Serial) auf den Metalio E-Ink4 Plus spielen.
// Dateien und Offsets kommen vom Hub (/api/flash/manifest), die Firmware holt der Hub aus dem Release.
import {ESPLoader, Transport} from './vendor/esptool.js';

const $ = (id) => document.getElementById(id);
const FLASH_BYTES = 16 * 1024 * 1024;
const READ_BLOCK = 0x40000;       // in Blöcken lesen: esptool-js hängt Stücke aneinander, große Lesevorgänge werden langsam
const CHIP = 'ESP32-S31';
let manifest = null, loader = null, transport = null, busy = false;

const log = (s) => { $('log').textContent += s + '\n'; $('log').scrollTop = 1e9; };
const terminal = {clean() { $('log').textContent = ''; }, writeLine: log, write: (s) => { $('log').textContent += s; }};
const kb = (n) => n >= 1048576 ? (n / 1048576).toFixed(1).replace('.', ',') + ' MB' : Math.round(n / 1024) + ' KB';

function unsupported(text) { $('nosupport').hidden = false; $('nosupport').textContent = text; $('connect').disabled = true; }
function progress(done, total, text) {
  $('prog').hidden = false; $('prog').value = total ? Math.round(done * 100 / total) : 0;
  $('go-msg').textContent = text;
}
function ready() {
  const ok = !!(manifest && loader) && !busy;
  $('go').disabled = !ok; $('s-go').setAttribute('aria-disabled', String(!(manifest && loader)));
}

// ---------------------------------------------------------------- 1. Firmware vom Hub
async function loadManifest() {
  try {
    const r = await fetch('api/flash/manifest', {headers: {'X-OWUI-Ink': '1'}, cache: 'no-store'});
    const d = await r.json().catch(() => ({}));
    if (r.status === 401) { $('fw-info').innerHTML = 'Bitte zuerst <a href="./">im Hub anmelden</a>, dann diese Seite neu laden.'; return; }
    if (!r.ok) { $('fw-info').textContent = d.detail || 'Der Hub hat keine Firmware (Fehler ' + r.status + ').'; return; }
    if (d.chip && d.chip !== 'esp32s31') {
      $('fw-info').textContent = 'Die Firmware ist für ' + d.chip + ', nicht für den ESP32-S31.'; return;
    }
    manifest = d;
    const total = d.parts.reduce((s, p) => s + p.size, 0);
    $('fw-info').textContent = 'OWUI Ink ' + d.version + ' · ' + kb(total) + ' · ' + (d.signed ? 'signiert' : 'unsigniert') +
      ' · ' + d.parts.map((p) => p.name + ' @ 0x' + p.offset.toString(16)).join(', ');
  } catch (e) { $('fw-info').textContent = 'Hub nicht erreichbar.'; }
  ready();
}

// ---------------------------------------------------------------- 2. Verbinden
$('connect').onclick = async () => {
  if (busy) return;
  try {
    if (transport) { try { await transport.disconnect(); } catch (e) { /* schon zu */ } }
    loader = null; ready();
    const port = await navigator.serial.requestPort({});
    transport = new Transport(port, true);
    $('chip').hidden = false; $('chip').className = 'pill busy'; $('chip').textContent = 'verbinde …';
    const l = new ESPLoader({transport, baudrate: 921600, romBaudrate: 115200, terminal, debugLogging: false});
    const desc = await l.main();
    if (!l.chip || l.chip.CHIP_NAME !== CHIP) {
      $('chip').className = 'pill err'; $('chip').textContent = (l.chip && l.chip.CHIP_NAME) || 'unbekannter Chip';
      log('Abbruch: Das ist kein ' + CHIP + ' – dieses Gerät wird nicht beschrieben.');
      await transport.disconnect(); transport = null; return;
    }
    loader = l;
    $('chip').className = 'pill ok'; $('chip').textContent = desc;
  } catch (e) {
    $('chip').hidden = false; $('chip').className = 'pill err'; $('chip').textContent = 'nicht verbunden';
    if (e && e.name !== 'NotFoundError') log('Fehler: ' + (e.message || e));
  }
  ready();
};

// ---------------------------------------------------------------- 3. Sichern und flashen
async function backup() {
  let mac = 'geraet';
  try { mac = (await loader.chip.readMac(loader)).replace(/:/g, ''); } catch (e) { /* ohne MAC */ }
  const parts = [];
  for (let addr = 0; addr < FLASH_BYTES; addr += READ_BLOCK) {
    progress(addr, FLASH_BYTES, 'Lese ' + kb(addr) + ' von ' + kb(FLASH_BYTES) + ' …');
    parts.push(await loader.readFlash(addr, READ_BLOCK));
  }
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob(parts, {type: 'application/octet-stream'}));
  a.download = 'original-' + mac + '.bin';
  document.body.append(a); a.click(); a.remove();
  setTimeout(() => URL.revokeObjectURL(a.href), 60000);
  log('Sicherung gespeichert: ' + a.download + ' (an Adresse 0x0 zurückschreiben, um sie wiederherzustellen)');
}

async function fetchPart(p) {
  const r = await fetch(p.url.replace(/^\//, ''), {cache: 'no-store'});
  if (!r.ok) throw new Error(p.name + ': Fehler ' + r.status);
  const data = new Uint8Array(await r.arrayBuffer());
  if (data.length !== p.size) throw new Error(p.name + ': unvollständig');
  return {data, address: p.offset};
}

$('go').onclick = async () => {
  if (!manifest || !loader || busy) return;
  const erase = document.querySelector('input[name=mode]:checked').value === 'erase';
  busy = true; ready();
  window.onbeforeunload = () => 'Flashen läuft';
  try {
    progress(0, 1, 'Lade Firmware vom Hub …');
    const files = [];
    for (const p of manifest.parts) files.push(await fetchPart(p));
    if ($('o-backup').checked) { await backup(); $('o-backup').checked = false; }
    if (erase) { progress(0, 1, 'Lösche den Speicher …'); await loader.eraseFlash(); }
    const total = files.reduce((s, f) => s + f.data.length, 0);
    const before = files.map((f, i) => files.slice(0, i).reduce((s, g) => s + g.data.length, 0));
    await loader.writeFlash({
      fileArray: files, flashMode: manifest.flash_mode, flashFreq: manifest.flash_freq, flashSize: manifest.flash_size,
      eraseAll: false, compress: true,
      reportProgress: (i, written, size) => progress(before[i] + written * files[i].data.length / Math.max(1, size), total,
        'Schreibe ' + manifest.parts[i].name + ' …'),
    });
    progress(1, 1, 'Fertig. Gerät startet neu …');
    await loader.after('hard_reset');
    log('Fertig: OWUI Ink ' + manifest.version + ' geschrieben.');
    $('go-msg').textContent = 'Fertig. Das Gerät startet mit OWUI Ink ' + manifest.version +
      (erase ? ' und zeigt die Einrichtung: dort WLAN und Hub eintragen.' : '.');
  } catch (e) {
    log('Fehler: ' + (e.message || e));
    $('go-msg').textContent = 'Fehlgeschlagen: ' + (e.message || e) + '. Gerät in den Bootmodus bringen und neu verbinden.';
  } finally {
    window.onbeforeunload = null;
    busy = false; ready();
  }
};

// ---------------------------------------------------------------- Start
if (!window.isSecureContext) unsupported('Flashen per USB geht nur über https (oder localhost). Öffne den Hub über seine https-Adresse.');
else if (!('serial' in navigator)) unsupported('Dieser Browser kann nicht per USB mit dem Gerät sprechen (Web Serial fehlt). Nimm Chrome oder Edge am Computer.');
loadManifest();
