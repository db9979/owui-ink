// Browser-Test: Hub mit Konten (OWUI_INK_ACCOUNTS=on) + Mock-OpenWebUI.
//   node hub/tests/ui_accounts.cjs http://127.0.0.1:8810/ [screenshot-ordner]
// Prüft: Anmeldung (falsch/richtig) · Konto-Seite · Zugang anlegen · Gerät per Code koppeln ·
// Gerät spricht über den Hub mit OpenWebUI · Rollen (Nutzer ohne Verwaltung, Admin mit) · Abmelden.
const {chromium} = require('playwright');
const fs = require('fs');

const base = (process.argv[2] || 'http://127.0.0.1:8810/').replace(/\/?$/, '/');
const out = process.argv[3];
let failed = 0;
function check(cond, what) {
  console.log(`${cond ? 'OK  ' : 'FEHLER'} ${what}`);
  if (!cond) failed++;
}
const H = {'X-OWUI-Ink': '1', 'Content-Type': 'application/json'};
const post = (p, body, extra = {}) => fetch(base + p, {method: 'POST', headers: {...H, ...extra}, body: JSON.stringify(body)});

(async () => {
  if (out) fs.mkdirSync(out, {recursive: true});
  const browser = await chromium.launch();
  const ctx = await browser.newContext({viewport: {width: 1280, height: 900}, locale: 'de-DE'});
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', (e) => errors.push(e.message));
  page.on('console', (m) => { if (m.type() === 'error' && !/401|403|404|429/.test(m.text())) errors.push(m.text()); });   // 404: keine Werkstatt im Test
  const shot = async (name) => { if (out) await page.screenshot({path: `${out}/${name}.png`, fullPage: true}); };
  const shot2 = async (pg, name) => { if (out) await pg.screenshot({path: `${out}/${name}.png`}); };
  const toast = async (re) => {
    try { await page.waitForFunction((src) => [...document.querySelectorAll('.toast')].some((t) => new RegExp(src).test(t.textContent)), re.source, {timeout: 8000}); return true; }
    catch (e) { return false; }
  };

  // Ohne Anmeldung: Anmeldeseite, keine Daten
  check((await fetch(base + 'api/devices', {headers: H})).status === 401, 'API ohne Anmeldung gesperrt');
  await page.goto(base);
  await page.waitForSelector('#login:not([hidden])');
  check(await page.isVisible('#login-form'), 'Anmeldeseite erscheint');
  await shot('acc_login');
  await page.fill('#l-email', 'ben@mock.test'); await page.fill('#l-pass', 'falsch'); await page.click('#l-go');
  await page.waitForSelector('#l-err:not([hidden])');
  check(/fehlgeschlagen/.test(await page.textContent('#l-err')), 'Falsches Passwort: Hinweis');

  // Ben (Nutzer) meldet sich an
  await page.fill('#l-pass', 'mock-pass'); await page.click('#l-go');
  await page.waitForSelector('#login', {state: 'hidden'});
  await page.waitForSelector('#nav a[data-s="konto"]:not([hidden])');
  check(true, 'Angemeldet, Konto in der Navigation');
  check(await page.isHidden('#nav a[data-s="system"]') && await page.isHidden('#nav a[data-s="einrichtung"]'),
    'Nutzer sieht keine Verwaltung (System, Einrichtung)');
  const cookies = await ctx.cookies();
  const ck = cookies.find((c) => c.name === 'owui_ink_session');
  check(ck && ck.httpOnly && ck.sameSite === 'Strict', 'Sitzungs-Cookie HttpOnly und SameSite=Strict');
  check(!(await page.evaluate(() => document.cookie)).includes('owui_ink_session'), 'Seite kann das Cookie nicht lesen');

  await page.click('#nav a[data-s="konto"]'); await page.waitForTimeout(400);
  check(/Ben/.test(await page.textContent('#k-who')), 'Konto zeigt den Namen');
  check(/fehlt/.test(await page.textContent('#k-acc-pill')), 'Zugang fehlt noch');

  // Gerät beginnt die Kopplung (wie die Firmware), Ben gibt den Code ein
  const start = await (await post('api/device/pair/start', {name: 'OWUI Ink 4F2A'})).json();
  check(/^[A-Z2-9]{4}-[A-Z2-9]{4}$/.test(start.user_code || ''), `Gerät bekommt einen Code (${start.user_code})`);
  const poll = async () => (await post('api/device/pair/poll', {device_code: start.device_code})).json();
  check((await poll()).status === 'pending', 'Gerät wartet auf Bestätigung');
  await page.fill('#k-code', start.user_code.replace('-', '').toLowerCase());
  check(await page.inputValue('#k-code') === start.user_code, 'Code-Feld formatiert XXXX-XXXX');
  await page.fill('#k-name', 'Küche');
  await page.click('#k-pair');
  await page.waitForFunction(() => /gekoppelt/.test(document.querySelector('#k-pair-msg').textContent), null, {timeout: 8000}).catch(() => {});
  check(/„Küche“ ist gekoppelt/.test(await page.textContent('#k-pair-msg')), 'Hub bestätigt die Kopplung');
  await new Promise((r) => setTimeout(r, 2200));
  const got = await poll();
  check(got.status === 'approved' && got.hub_token && !String(got.hub_token).startsWith('sk-'), 'Gerät bekommt nur ein Hub-Token');
  const dev = {Authorization: 'Bearer ' + got.hub_token};

  // Ohne Zugang: Gerät bekommt 401 mit Hinweis; mit Zugang geht es über den Hub
  let r = await fetch(base + 'api/device/owui/api/models', {headers: dev});
  check(r.status === 401, 'Ohne Zugang: Gerät erfährt, dass er fehlt');
  await page.click('#k-create'); await page.click('#dlg-ok');
  check(await toast(/Zugang angelegt/), 'Zugang angelegt');
  check(/API-Schlüssel/.test(await page.textContent('#k-acc-pill')), 'Zugang: API-Schlüssel');
  r = await fetch(base + 'api/device/owui/api/models', {headers: dev});
  check(r.status === 200, 'Gerät spricht über den Hub mit OpenWebUI');
  await page.waitForTimeout(4500);
  check(/Küche/.test(await page.textContent('#k-devs')), 'Gerät in „Meine Geräte“');
  // umbenennen
  await page.click('#k-devs .item button:has-text("Umbenennen")');
  await page.fill('#dlg-line', 'Küche oben'); await page.click('#dlg-ok');
  check(await toast(/Umbenannt/), 'Gerät umbenannt');
  await page.waitForFunction(() => /Küche oben/.test(document.querySelector('#k-devs').textContent), null, {timeout: 5000}).catch(() => {});
  check(/Küche oben/.test(await page.textContent('#k-devs')), 'Neuer Name in „Meine Geräte“');
  // Anmeldungen: dieses Fenster steht oben
  await page.waitForSelector('#k-sess .item', {timeout: 5000}).catch(() => {});
  check(/dieses Fenster/.test(await page.textContent('#k-sess')), 'Anmeldungen: dieses Fenster');
  check(/Chrom/.test(await page.textContent('#k-sess')), 'Anmeldung mit Browser erkennbar');
  // Zugang prüfen
  await page.click('#k-check');
  check(await toast(/Zugang gilt/), 'Zugang prüfen: gilt');
  await shot('acc_konto');

  // Gerät meldet sich; in der Geräteansicht wählbar
  await fetch(base + 'api/device/report', {method: 'POST', headers: {...H, ...dev},
    body: JSON.stringify({version: '0.27.0', settings: {}, words: [], status: {battery: 64, online: true, screen: 'conversation'}})});
  await page.click('#nav a[data-s="geraet"]'); await page.waitForTimeout(600);
  check(await page.isVisible('#devselw'), 'Geräteauswahl (virtuelles Gerät und Küche)');
  const opt = await page.$$eval('#devsel option', (os) => os.map((o) => o.textContent));
  check(opt.includes('Küche oben') && opt.includes('Virtuelles Gerät'), `Auswahl: ${opt.join(', ')}`);
  await page.selectOption('#devsel', {label: 'Küche oben'}); await page.waitForTimeout(600);
  check(/64 %/.test(await page.textContent('#dstatus')), 'Zustand der Küche angezeigt');
  await shot('acc_geraet');

  // Mitteilungen: auch für Nutzer, mit dem eigenen Zugang
  await page.click('#nav a[data-s="inhalte"]'); await page.waitForTimeout(300);
  check(await page.isVisible('[data-t="mitteilungen"]'), 'Nutzer sieht den Tab Mitteilungen');
  await page.click('[data-t="mitteilungen"]');
  await page.waitForSelector('#ib_who:not([hidden])');
  check(/Deine eigenen Mitteilungen/.test(await page.textContent('#ib_who')), 'Mitteilungen sind die eigenen');
  await shot('acc_mitteilungen');

  // Abmelden
  await page.click('#nav a[data-s="konto"]'); await page.waitForTimeout(300);
  await page.click('#k-logout');
  await page.waitForSelector('#login:not([hidden])');
  check(true, 'Abgemeldet: Anmeldeseite');

  // Anna (Admin) sieht die Verwaltung, aber nicht Bens Gerät
  await page.fill('#l-email', 'anna@mock.test'); await page.fill('#l-pass', 'mock-pass'); await page.click('#l-go');
  await page.waitForSelector('#nav a[data-s="system"]:not([hidden])', {timeout: 8000}).catch(() => {});
  check(await page.isVisible('#nav a[data-s="system"]'), 'Admin sieht System');
  await page.click('#nav a[data-s="einrichtung"]'); await page.waitForTimeout(500);
  check(await page.isVisible('#p-acc') && await page.isHidden('#p-steps') && /Ältere Geräte/.test(await page.textContent('#nav a[data-s="einrichtung"]')), 'Ältere Geräte: Hinweis auf Konto statt Code erzeugen');
  check(!/Küche/.test(await page.textContent('#plist')), 'Einrichtung: nur ältere Geräte, nicht Bens');
  await shot('acc_einrichtung');
  // älteres Gerät (vor den Konten gekoppelt, vom Testskript angelegt): Ben zuordnen
  if (/Altes Gerät/.test(await page.textContent('#plist'))) {
    await page.click('#plist .item button:has-text("Konto zuordnen")');
    await page.waitForSelector('#dlg-sel:not([hidden])');
    const labels = await page.$$eval('#dlg-sel option', (os) => os.map((o) => o.textContent));
    check(labels.some((l) => /Ben/.test(l)), 'Auswahl der Konten: ' + labels.join(' | '));
    await shot('acc_zuordnen');
    await page.selectOption('#dlg-sel', {label: labels.find((l) => /Ben/.test(l))}); await page.click('#dlg-ok');
    check(await toast(/Zugeordnet/), 'Älteres Gerät Ben zugeordnet');
    const legacy = {...H, Authorization: 'Bearer legacy-tok'};
    const rep = await (await fetch(base + 'api/device/report', {method: 'POST', headers: legacy, body: JSON.stringify({version: '0.30.0', settings: {}, words: []})})).json();
    check(rep.move && rep.move.owui_path === '/api/device/owui', 'Gerät wird zum Umstellen aufgefordert');
    check((await fetch(base + 'api/device/owui/api/models', {headers: legacy})).status === 200, 'Danach über den Hub mit Bens Zugang');
    await page.waitForTimeout(300);
    check(!/Altes Gerät/.test(await page.textContent('#plist')), 'Nicht mehr unter „Ältere Geräte“');
  } else check(false, 'Testskript hat kein älteres Gerät angelegt');
  const devs = await page.evaluate(async () => (await (await fetch('/api/devices', {headers: {'X-OWUI-Ink': '1'}})).json()).devices.map((d) => d.name));
  check(!devs.includes('Küche'), `Admin sieht Bens Gerät nicht (${devs.join(', ')})`);

  // Zwei-Faktor-Anmeldung (OpenWebUI-MFA): nach dem Passwort der Code aus der App
  const ctx4 = await browser.newContext({viewport: {width: 1280, height: 900}});
  const p4 = await ctx4.newPage();
  await p4.goto(base); await p4.waitForSelector('#login:not([hidden])');
  await p4.fill('#l-email', 'mara@mock.test'); await p4.fill('#l-pass', 'mock-pass'); await p4.click('#l-go');
  await p4.waitForSelector('#l-mfa:not([hidden])');
  check(await p4.isHidden('#l-step1') && /Bestätigen/.test(await p4.textContent('#l-go')), 'MFA: Code-Feld statt E-Mail und Passwort');
  check(await p4.getAttribute('#l-code', 'autocomplete') === 'one-time-code', 'MFA: Feld für Einmal-Codes');
  await shot2(p4, 'acc_mfa');
  await p4.fill('#l-code', '123456'); await p4.click('#l-go');
  await p4.waitForSelector('#login', {state: 'hidden', timeout: 8000}).catch(() => {});
  check(await p4.isHidden('#login'), 'MFA: mit Code angemeldet');
  await p4.click('#nav a[data-s="konto"]'); await p4.waitForTimeout(300);
  check(/Mara/.test(await p4.textContent('#k-who')), 'MFA: Konto zeigt Mara');
  // Eigenen API-Schlüssel eintragen (OpenWebUI kennt nur den Hinweis sk-…5e5e)
  await p4.click('#k-paste-show');
  await p4.fill('#k-key', 'sk-' + 'ab'.repeat(16)); await p4.click('#k-paste-go'); await p4.waitForTimeout(600);
  check(/fehlt/.test(await p4.textContent('#k-acc-pill')) && await p4.isVisible('#k-key'), 'Fremder Schlüssel wird abgelehnt, Feld bleibt offen');
  await p4.fill('#k-key', ' sk-' + '5e'.repeat(16) + ' '); await p4.click('#k-paste-go');
  await p4.waitForFunction(() => /API-Schlüssel/.test(document.querySelector('#k-acc-pill').textContent), null, {timeout: 8000}).catch(() => {});
  check(/API-Schlüssel/.test(await p4.textContent('#k-acc-pill')), 'Eigener Schlüssel angenommen');
  await ctx4.close();

  // Mit dem Hub-Passwort angemeldet (Browser schickt es weiter): Konto-Anmeldung geht vor, Abmelden führt zurück
  const ctx3 = await browser.newContext({viewport: {width: 1280, height: 900},
    extraHTTPHeaders: {Authorization: 'Basic ' + Buffer.from('admin:geheim').toString('base64')}});
  const p3 = await ctx3.newPage();
  await p3.goto(base); await p3.waitForTimeout(800);
  check(await p3.isHidden('#login') && await p3.isVisible('#nav a[data-s="system"]'), 'Hub-Passwort: Verwaltung ohne Konto');
  await p3.click('#nav a[data-s="konto"]'); await p3.waitForTimeout(300);
  check(await p3.isVisible('#k-basic') && await p3.isHidden('#k-mine'), 'Konto: Hinweis „mit dem Hub-Passwort angemeldet“');
  await shot2(p3, 'acc_basic');
  await p3.click('#k-signin');
  check(await p3.isVisible('#login') && await p3.isVisible('#l-cancel'), 'Anmeldung mit Zurück-Knopf');
  await p3.fill('#l-email', 'ben@mock.test'); await p3.fill('#l-pass', 'mock-pass'); await p3.click('#l-go');
  await p3.waitForSelector('#login', {state: 'hidden'}); await p3.waitForTimeout(500);
  check(/Ben/.test(await p3.textContent('#k-who')) && await p3.isHidden('#k-basic'), 'Konto-Anmeldung geht vor das Hub-Passwort');
  check(await p3.isHidden('#nav a[data-s="system"]'), 'Als Ben: keine Verwaltung');
  await p3.click('#k-logout'); await p3.waitForTimeout(1200);
  await p3.click('#nav a[data-s="konto"]').catch(() => {}); await p3.waitForTimeout(300);
  check(await p3.isVisible('#k-basic'), 'Nach dem Abmelden: wieder Verwaltung mit Hub-Passwort');
  await ctx3.close();

  // Fremder Browser: 5 falsche Anmeldungen sperren die Adresse; Annas Sitzung läuft weiter, sie gibt frei
  const ctx2 = await browser.newContext({viewport: {width: 1280, height: 900}});
  const p2 = await ctx2.newPage();
  await p2.goto(base); await p2.waitForSelector('#login:not([hidden])');
  for (let i = 0; i < 5; i++) {
    await p2.fill('#l-email', 'fremd@mock.test'); await p2.fill('#l-pass', 'falsch' + i); await p2.click('#l-go');
    await p2.waitForSelector('#l-err:not([hidden])'); await p2.waitForTimeout(150);
  }
  check(/Gesperrt für noch 60 Minuten/.test(await p2.textContent('#l-err')), 'Nach 5 Fehlanmeldungen gesperrt: ' + (await p2.textContent('#l-err')));
  await p2.fill('#l-email', 'ben@mock.test'); await p2.fill('#l-pass', 'mock-pass'); await p2.click('#l-go'); await p2.waitForTimeout(400);
  check(await p2.isVisible('#login'), 'Auch mit richtigem Passwort gesperrt');
  await shot2(p2, 'acc_gesperrt');
  await page.click('#nav a[data-s="system"]');
  await page.waitForSelector('#sec-list .item .title');
  check(/127\.0\.0\.1/.test(await page.textContent('#sec-list')), 'Admin sieht die gesperrte Adresse');
  check(/falsche Anmeldung/.test(await page.textContent('#sec-list')), 'mit Grund');
  await shot('acc_sperre');
  const inbox = await page.evaluate(async () => (await (await fetch('/api/device/inbox', {headers: {'X-OWUI-Ink': '1'}})).json()).items);
  check(inbox.some((i) => i.title === 'Adresse gesperrt' && /127\.0\.0\.1/.test(i.text)), 'Admin bekommt eine Mitteilung über die Sperre');
  await page.waitForSelector('#cst-list .item');
  check(/erreichbar/.test(await page.textContent('#cst-list')) && /Zugänge der Konten/.test(await page.textContent('#cst-list')), 'Zustand: OpenWebUI und Zugänge');
  const bak = await page.evaluate(async () => { const r = await fetch('/api/backup?books=0'); return [r.status, r.headers.get('content-type'), (await r.arrayBuffer()).byteLength]; });
  check(bak[0] === 200 && /zip/.test(bak[1]) && bak[2] > 100, 'Sicherung herunterladbar (' + bak.join(', ') + ')');
  await shot('acc_system');
  await page.click('#sec-list .item button');
  check(await toast(/freigegeben/), 'Admin gibt die Adresse frei');
  await p2.fill('#l-pass', 'mock-pass'); await p2.click('#l-go');
  await p2.waitForSelector('#login', {state: 'hidden', timeout: 8000}).catch(() => {});
  check(!(await p2.isVisible('#login')), 'Danach klappt die Anmeldung');
  await ctx2.close();

  // Firmware-Karte (Hub mit abgelegter Firmware, Holen aus) und automatische Sicherungen
  await page.waitForSelector('#fw-list .item');
  check(/Version 0\.99\.0/.test(await page.textContent('#fw-list')) && /Web-Flasher bereit/.test(await page.textContent('#fw-list')), 'Firmware-Karte: Version im Hub');
  check(await page.isVisible('#fw-warn') && /nicht signiert/.test(await page.textContent('#fw-warn')), 'Warnung: unsigniert');
  check(await page.isVisible('#bak-auto'), 'Sicherung: automatische Sicherungen sichtbar');
  await page.locator('#fw').scrollIntoViewIfNeeded(); await shot('acc_firmware');

  // Konten (Admins): Personen, Abmelden erzwingen, Protokoll
  await page.click('#nav a[data-s="konten"]');
  await page.waitForSelector('#ac-list .item');
  check(/Ben/.test(await page.textContent('#ac-list')) && /Anmeldung/.test(await page.textContent('#ac-list')), 'Konten: Liste mit Ben');
  await shot('acc_konten');
  const benRow = page.locator('#ac-list .item', {hasText: 'ben@mock.test'});
  if (await benRow.locator('button', {hasText: 'Abmelden erzwingen'}).isEnabled()) {
    await benRow.locator('button', {hasText: 'Abmelden erzwingen'}).click();
    await page.click('#dlg-ok');
    check(await toast(/Anmeldungen beendet/), 'Ben überall abgemeldet');
  }
  await page.click('[data-tabs="konten"] button[data-t="protokoll"]');
  await page.waitForSelector('#au-list .item');
  const proto = await page.textContent('#au-list');
  check(/Anmeldung/.test(proto) && /Adresse (gesperrt|entsperrt)/.test(proto), 'Protokoll mit deutschen Beschriftungen');
  await page.fill('#au-q', 'ip-blocked'); await page.waitForTimeout(700);
  check((await page.locator('#au-list .item').count()) >= 1 && !/Anmeldung fehlgeschlagen/.test(await page.textContent('#au-list')), 'Protokoll filtern');
  await shot('acc_protokoll');

  // Web-Flasher: Seite lädt, Manifest vom Hub, esptool-js als Modul geladen
  const pf = await ctx.newPage();
  pf.on('pageerror', (e) => errors.push('flash: ' + e.message));
  await pf.goto(base + 'flash.html');
  await pf.waitForFunction(() => /OWUI Ink 0\.99\.0/.test(document.querySelector('#fw-info').textContent), null, {timeout: 5000}).catch(() => {});
  check(/OWUI Ink 0\.99\.0/.test(await pf.textContent('#fw-info')), 'Web-Flasher: Firmware vom Hub (' + await pf.textContent('#fw-info') + ')');
  check(await pf.isVisible('#connect'), 'Web-Flasher: Verbinden-Knopf');
  check(await pf.isDisabled('#go'), 'Web-Flasher: Flashen erst nach dem Verbinden');
  await pf.screenshot({path: out + '/acc_flash.png', fullPage: true});
  await pf.close();

  check(errors.length === 0, 'keine Fehler in der Konsole' + (errors.length ? ': ' + errors.slice(0, 3).join(' | ') : ''));
  await browser.close();
  console.log(failed ? `${failed} Prüfung(en) fehlgeschlagen` : 'Alle Prüfungen bestanden');
  process.exit(failed ? 1 : 0);
})();
