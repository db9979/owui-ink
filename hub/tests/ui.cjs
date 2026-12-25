// Browser-Test der Hub-Oberfläche: Hub + Mock-OpenWebUI + Mock-Werkstatt + Chromium.
//   node hub/tests/ui.cjs http://127.0.0.1:8810/ [screenshot-ordner]
// Prüft: Navigation aller Bereiche (Desktop und Handy) · Einstellungen senden · Kachel speichern ·
// EPUB hoch- und wieder löschen · Kopplungscode · Verbindungsprüfung · Werkstatt-Auftrag bis „übernommen“ ·
// keine doppelten IDs, keine Fehler in der Konsole.
const {chromium} = require('playwright');
const fs = require('fs');
const path = require('path');

const base = (process.argv[2] || 'http://127.0.0.1:8810/').replace(/\/?$/, '/');
const out = process.argv[3];
let failed = 0;
function check(cond, what) {
  console.log(`${cond ? 'OK  ' : 'FEHLER'} ${what}`);
  if (!cond) failed++;
}
const H = {'X-OWUI-Ink': '1'};
const get = async (p) => (await fetch(base + p, {headers: H})).json();

(async () => {
  if (out) fs.mkdirSync(out, {recursive: true});
  const browser = await chromium.launch();
  const ctx = await browser.newContext({viewport: {width: 1440, height: 900}, locale: 'de-DE'});
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', (e) => errors.push(e.message));
  page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
  const shot = async (name) => { if (out) await page.screenshot({path: `${out}/${name}.png`, fullPage: true}); };
  const nav = async (s) => { await page.click(`#nav a[data-s="${s}"]`); await page.waitForTimeout(400); };
  const toast = async (re) => {
    try { await page.waitForFunction((src) => [...document.querySelectorAll('.toast')].some((t) => new RegExp(src).test(t.textContent)), re.source, {timeout: 8000}); return true; }
    catch (e) { return false; }
  };

  await page.goto(base);
  await page.waitForSelector('#nav a[aria-current=page]');
  check(await page.getAttribute('#nav a[aria-current=page]', 'data-s') === 'uebersicht', 'Start in der Übersicht');
  await page.waitForFunction(() => !document.querySelector('#nav a[data-s="werkstatt"]').hidden, null, {timeout: 8000}).catch(() => {});
  check(await page.isVisible('#nav a[data-s="werkstatt"]'), 'Werkstatt in der Navigation (Hub kennt sie)');
  await shot('ui_uebersicht');

  // Jeder Bereich zeigt genau seinen Abschnitt
  for (const s of ['geraet', 'inhalte', 'werkstatt', 'einrichtung', 'system', 'uebersicht']) {
    await nav(s);
    const shown = await page.$$eval('section[data-section]', (els) => els.filter((e) => !e.hidden).map((e) => e.id));
    check(shown.length === 1 && shown[0] === 's-' + s && page.url().endsWith('#' + s), `Bereich ${s} geöffnet`);
  }

  // Gerät → Einstellungen: Änderung aktiviert die Speicherleiste, Senden landet im Hub
  await nav('geraet');
  check(await page.isDisabled('#dsave'), 'Senden ohne Änderung gesperrt');
  await page.fill('#s_volume', '30');
  await page.click('#s_font button[data-v="2"]');
  await page.click('label.switch:has(#s_dock_light)');
  await page.selectOption('#s_tz', 'GMT0BST,M3.5.0/1,M10.5.0');
  check(!(await page.isDisabled('#dsave')), 'Änderung aktiviert „An das Gerät senden“');
  const dock = await page.isChecked('#s_dock_light');
  await page.click('#dsave');
  check(await toast(/Gesendet/), 'Rückmeldung „Gesendet“');
  const st = (await get('api/device/settings')).settings || {};
  check(st.volume === 30 && st.font === 2 && st.dock_light === dock && st.tz === 'GMT0BST,M3.5.0/1,M10.5.0', `Hub hat die Werte (${JSON.stringify(st)})`);
  await shot('ui_geraet');

  // Erinnerungen: anlegen und löschen
  await page.fill('#remat', '2030-05-04T17:30');
  await page.fill('#remtext', 'Tee kochen');
  await page.click('#remadd');
  check(await toast(/Erinnerung gespeichert/), 'Erinnerung gespeichert');
  let rem = await get('api/device/reminders');
  check(rem.items.length === 1 && rem.items[0].text === 'Tee kochen', `Erinnerung im Hub (${JSON.stringify(rem)})`);
  check(/Tee kochen/.test(await page.textContent('#remlist')), 'Erinnerung in der Liste');
  await page.click('#remlist button[aria-label*="Tee kochen"]');
  check(await toast(/Gelöscht/), 'Erinnerung gelöscht');
  rem = await get('api/device/reminders');
  check(rem.items.length === 0 && rem.rev === 2, 'Hub-Liste leer, rev 2');

  // Schnellstart: Kachel hinzufügen und speichern
  await page.click('[data-tabs="geraet"] button[data-t="schnellstart"]');
  await page.waitForSelector('#qrows .qcard');
  const before = await page.$$eval('#qrows .qcard', (c) => c.length);
  await page.click('#qadd');
  const card = page.locator('#qrows .qcard').last();
  await card.locator('input.qlabel').fill('Witz');
  await card.locator('textarea').fill('Erzähl mir einen kurzen Witz.');
  await card.locator('label.switch', {hasText: 'Websuche'}).click();
  await page.click('#qsave');
  check(await toast(/Gespeichert/), 'Kacheln gespeichert');
  const q = (await get('api/device/quick')).actions || [];
  check(q.length === before + 1 && q[q.length - 1].label === 'Witz' && q[q.length - 1].web === true, `Neue Kachel im Hub (${q.length} Kacheln)`);
  check(page.url().endsWith('#geraet/schnellstart'), 'Reiter steht in der Adresse');
  await shot('ui_schnellstart');
  await page.click('#qreset'); await page.click('#dlg-ok');
  check(await toast(/Vorgaben/), 'Vorgaben über den Dialog wiederhergestellt');

  // Inhalte: Ordner anlegen, EPUB hochladen und verschieben, PDF in den Ordner, löschen (Dialoge)
  await nav('inhalte');
  const epub = require('child_process').execFileSync('python3', [path.join(__dirname, 'make_sample_epub.py')]);
  const tmp = path.join(require('os').tmpdir(), 'owui-ui-test.epub'); fs.writeFileSync(tmp, epub);
  const pdf = require('child_process').execFileSync('python3', [path.join(__dirname, 'make_sample_pdf.py')]);
  const tmpPdf = path.join(require('os').tmpdir(), 'Physik_Skript.pdf'); fs.writeFileSync(tmpPdf, pdf);
  await page.setInputFiles('#bfile', tmp);
  check(await toast(/hinzugefügt/), 'EPUB hochgeladen');
  await page.waitForSelector('#blist .item.book');
  check(/Effi Briest/.test(await page.textContent('#blist')), 'Buch in der Liste');
  await page.click('#bnewdir'); await page.fill('#dlg-line', 'Romane'); await page.click('#dlg-ok');
  check(await toast(/Ordner angelegt/), 'Ordner angelegt');
  check(/Romane/.test(await page.textContent('#bcrumbs')), 'Brotkrumen zeigen den neuen Ordner');
  await page.click('#bcrumbs button:has-text("Alle Bücher")');
  await page.click('#blist .item.book button:has-text("Verschieben")');
  await page.fill('#dlg-line', 'Romane'); await page.click('#dlg-ok');
  check(await toast(/Verschoben nach „Romane“/), 'Buch in den Ordner verschoben');
  await page.waitForSelector('#blist .item.folder');
  check(/1 Buch/.test(await page.textContent('#blist .item.folder')), 'Ordner zählt das Buch');
  await page.click('#blist .item.folder');
  await page.setInputFiles('#bfile', tmpPdf);
  check(await toast(/Physik-Skript.*hinzugefügt \(2 Kapitel\)/), 'PDF in den Ordner hochgeladen, Kapitel aus Überschriften');
  await page.waitForSelector('#blist .item.book .badge:has-text("PDF")');
  check((await page.$$('#blist .item.book')).length === 2, 'Ordner zeigt EPUB und PDF');
  // PDF-Darstellung umschalten (Seitenansicht)
  const pdfRow = '#blist .item.book:has(.badge:has-text("PDF"))';
  check(await page.$eval(pdfRow + ' select.bmode', (s) => s.value) === 'text', 'PDF startet als Text mit Bildern');
  await page.selectOption(pdfRow + ' select.bmode', 'seiten');
  check(await toast(/Darstellung geändert/), 'Darstellung auf Seiten umgestellt');
  await page.locator(pdfRow + ' select.bmode').filter({ has: page.locator('option[value="seiten"]:checked') }).waitFor();
  check(/1 Kapitel/.test(await page.textContent(pdfRow + ' .meta')), 'Seitenansicht: Kapitel aus Seiten');
  await page.fill('#bsearch', 'physik');
  check((await page.$$('#blist .item.book')).length === 1, 'Suche filtert');
  await page.fill('#bsearch', '');
  await shot('ui_buecher');
  for (let i = 0; i < 2; i++) {
    await page.click('#blist .item.book >> nth=0 >> button:has-text("Löschen")'); await page.click('#dlg-ok');
    check(await toast(/Gelöscht/), 'Buch gelöscht');
    await page.waitForTimeout(300);
  }
  await page.click('#bcrumbs button:has-text("Alle Bücher")');
  await page.click('#blist .item.folder button:has-text("Auflösen")'); await page.click('#dlg-ok');
  check(await toast(/aufgelöst/), 'Ordner aufgelöst');
  await page.click('[data-tabs="inhalte"] button[data-t="foto"]');
  await page.waitForSelector('#pqr svg');
  check(/photo\.html$/.test(await page.textContent('#purl')), 'QR-Code zur Foto-Seite');

  // Einrichtung: Kopplungscode
  await nav('einrichtung');
  await page.fill('#pu1', 'http://192.168.1.10:3000');
  await page.click('#pgo');
  await page.waitForSelector('#pbox:not([hidden])');
  check(/^\d{3} \d{3}$/.test((await page.textContent('#pcode')).trim()), `Kopplungscode ${(await page.textContent('#pcode')).trim()}`);
  await shot('ui_einrichtung');

  // System: Verbindung prüfen (Mock-OpenWebUI)
  await nav('system');
  await page.click('#stgo');
  await page.waitForSelector('#stlist .item', {timeout: 30000});
  check(await page.$$eval('#stlist .item', (i) => i.length) >= 3, 'Prüfliste gefüllt');
  await page.waitForFunction(() => document.getElementById('usrc').textContent.length > 0, null, {timeout: 20000}).catch(() => {});
  check(/^Update-Quelle: (GitHub|Gitea)/.test(await page.textContent('#usrc')), 'Update-Quelle sichtbar');
  await page.waitForSelector('#sec-list .empty');
  check(/Keine Adresse gesperrt/.test(await page.textContent('#sec-list')), 'Gesperrte Adressen: keine');
  await page.waitForFunction(() => document.getElementById('uautoinfo').textContent.length > 0, null, {timeout: 5000}).catch(() => {});
  check(/PORTAINER_URL/.test(await page.textContent('#uautoinfo')) && await page.isDisabled('#uauto'),
    'Nachts aktualisieren: ohne Portainer ausgegraut mit Hinweis');
  await nav('uebersicht');
  check(!/Noch nicht geprüft/.test(await page.textContent('#o-owui')), 'Übersicht zeigt das Prüfergebnis');

  // Werkstatt: Auftrag geben, bis „bereit“, Diff zeigen, übernehmen (Dialog)
  await nav('werkstatt');
  await page.waitForFunction(() => /nicht erreichbar/.test(document.querySelector('#wstat')?.textContent || ''), null, {timeout: 5000}).catch(() => {});
  check(/Agent nicht erreichbar/.test(await page.textContent('#wstat')), 'Statuszeile: Agent (noch) nicht erreichbar');
  await page.click('#wcheck');
  await page.waitForFunction(() => /Modell antwortet/.test(document.querySelector('#wcheckres')?.textContent || ''), null, {timeout: 8000}).catch(() => {});
  check(/Modell antwortet: mock/.test(await page.textContent('#wcheckres')), 'Verbindung testen zeigt das Ergebnis');
  await page.waitForFunction(() => /Agent läuft/.test(document.querySelector('#wstat')?.textContent || ''), null, {timeout: 5000}).catch(() => {});
  check(/Agent läuft/.test(await page.textContent('#wstat')), 'Statuszeile nach dem Test: Agent läuft');
  await shot('ui_werkstatt_check');
  // Modell-Verbindung im Hub einstellen: Modelle laden, falsches Modell → Schritt „Modell“ rot, Karte offen
  await page.waitForSelector('#wllmbtn:not([hidden])', {timeout: 5000}).catch(() => {});
  await page.click('#wllmbtn');
  check(await page.isVisible('#wllm'), 'Modell-Verbindung aufklappbar');
  check(/aus dem Stack/.test(await page.textContent('#wllm-src-model')), 'Herkunft: aus dem Stack');
  await page.click('#wllm-load');
  await page.waitForFunction(() => document.querySelectorAll('#wllm-models option').length > 0, null, {timeout: 5000}).catch(() => {});
  check(await page.$$eval('#wllm-models option', (l) => l.length) === 3, 'Modelle geladen (Auswahlliste)');
  await page.fill('#wllm-model', 'gibts-nicht');
  await page.click('#wllm-save');
  await page.waitForFunction(() => /antwortet nicht/.test(document.querySelector('#wcheckres')?.textContent || ''), null, {timeout: 8000}).catch(() => {});
  check(await page.$$eval('#wcheckres .wcheck-steps li.err', (l) => l.some((x) => /Modell/.test(x.textContent))), 'Test zeigt Schritt Modell rot');
  check(/im Hub gesetzt/.test(await page.textContent('#wllm-src-model')), 'Herkunft: im Hub gesetzt');
  await shot('ui_werkstatt_llm');
  await page.fill('#wllm-model', 'qwen38-27b-unsloth-nvfp4');
  await page.click('#wllm-save');
  await page.waitForFunction(() => /Modell antwortet: qwen38/.test(document.querySelector('#wcheckres')?.textContent || ''), null, {timeout: 8000}).catch(() => {});
  check(/Modell antwortet: qwen38/.test(await page.textContent('#wcheckres')), 'Neues Modell antwortet');
  page.once('dialog', (d) => d.accept());
  await page.click('#wllm-reset');
  await page.waitForFunction(() => /aus dem Stack/.test(document.querySelector('#wllm-src-model')?.textContent || ''), null, {timeout: 5000}).catch(() => {});
  check(/aus dem Stack/.test(await page.textContent('#wllm-src-model')), 'Zurücksetzen auf Stack-Werte');
  await page.click('#wllmbtn');
  await page.fill('#wtext', 'Mache den Hinweis Halten zum Sprechen kurz');
  await page.keyboard.press('Control+Enter');
  check(await toast(/Auftrag angenommen/), 'Auftrag per Strg+Enter gesendet');
  await page.waitForFunction(() => /bereit/.test(document.querySelector('#wdetail .wd-head .pill')?.textContent || ''), null, {timeout: 30000}).catch(() => {});
  check(/bereit/.test(await page.textContent('#wdetail .wd-head .pill')), 'Auftrag bereit');
  check(await page.isVisible('#wdetail a[href="vorschau/"]'), 'Knopf „Vorschau öffnen“');
  check(await page.$$eval('#wdetail .bubble.me', (l) => l.length) >= 1, 'Gespräch: Auftrag als Blase');
  check(await page.$$eval('#wdetail .wsteps li.done', (l) => l.length) >= 3, 'Fortschritt bis „Bereit“');
  check(await page.isVisible('#wdetail .composer textarea'), 'Antwortfeld zum Nachbessern');
  await page.click('#wdetail .composer .chip >> nth=0');
  check((await page.inputValue('#wdetail .composer textarea')).length > 0, 'Schnellbaustein füllt das Antwortfeld');
  await page.fill('#wdetail .composer textarea', '');
  await page.click('#wdetail .wd-tabs button:has-text("Prüfungen")');
  check(await page.$$eval('#wdetail .checklist li.ok', (l) => l.length) > 0, 'Prüfungen als Liste');
  await page.click('#wdetail .wd-tabs button:has-text("Änderungen")');
  await page.waitForSelector('#wdetail .diff details');
  check(await page.$$eval('#wdetail .diff .a', (l) => l.length) > 0, 'Diff mit eingefärbten Zeilen');
  await shot('ui_werkstatt');
  // Lange Logzeilen in zugeklappten Schrittgruppen (nach Nachbesserungen) dürfen die Seite nicht verbreitern
  await page.evaluate(() => {
    const long = 'Fehler: git add -A: The following paths are ignored by one of your .gitignore files: build hint: Use -f if you really want to add them. hint: Turn this message off by running "git config advice.addIgnoredFile false"';
    const log = ['Aufgabe angelegt', ...Array(40).fill('liest hub/app/main.py'), long, 'Nachbessern: mach weiter', ...Array(10).fill('ändert hub/app/epub.py'), long, 'Nachbessern: nochmal',
      'führt aus: git branch -a --list | head -30 && git status && git log --oneline -3 main',
      'Werkzeug bash fehlgeschlagen: The user has specified a rule which prevents you from using this specific tool call. Here are some of the relevant rules {"permission":"bash","pattern":"*","action":"deny"}'];
    wtab = 'gespraech';
    wshow({id: 99, title: 'Breitentest', text: 'Breitentest', state: 'arbeitet', detail: '', log, actions: ['abort'], files: [], checks: [],
      summary: 'Fertig. Die Grenze liegt jetzt bei 500 MB: `MAX_EPUB_BYTES` und `MAX_UNPACKED` in `hub/app/epub.py`; `hub/app/main.py:890` nimmt den Wert aus der Konstante, Zweig `werkstatt/3-upload-dateien-groesser-50mb-500`.'});
  });
  check(await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth + 1), 'Werkstatt passt in die Seitenbreite (lange Logzeilen)');
  check(await page.evaluate(() => [...document.querySelectorAll('#wdetail .bubble.me')].every((b) => b.getBoundingClientRect().right <= window.innerWidth)), 'Nachbesserungen sichtbar (nicht rechts abgeschnitten)');
  // Veraltetes Werkstatt-Image (Mock meldet 0.0.1): Warnung mit Re-pull-Hinweis, Version in der Pille
  check(/Werkstatt 0\.0\.1/.test(await page.textContent('#wstat')), 'Werkstatt-Version in der Statusanzeige');
  check(await page.isVisible('#wver') && /Re-pull/.test(await page.textContent('#wver')), 'Warnung bei veraltetem Werkstatt-Image');
  // Umgebungsfehler: eigener Hinweis statt „Nicht geschafft“
  await page.evaluate(() => wshow({id: 98, title: 'Umgebung', text: 'Umgebung', state: 'fehlgeschlagen', env_error: true,
    detail: 'Umgebungsfehler: Prüfung wasm scheitert auch auf main – liegt an der Werkstatt, nicht am Auftrag', log: [], actions: ['message', 'discard'], files: [], checks: [{stage: 'wasm', ok: false, secs: 2}], summary: ''}));
  check(/liegt nicht am Auftrag/.test(await page.textContent('#wdetail .env-error').catch(() => '')), 'Umgebungsfehler wird als solcher erklärt');
  // Planmodus: erst Plan, nichts geändert; Plan ändern; dann umsetzen bis „bereit“
  const firstTask = await page.evaluate(() => wsel);
  await page.evaluate(() => { location.hash = '#werkstatt'; }); await page.waitForTimeout(300);
  await page.check('#wplan');
  await page.fill('#wtext', 'Ändere den Hinweis Halten zum Sprechen');
  await page.click('#wgo');
  check(await toast(/erst kommt ein Plan/), 'Auftrag mit „Erst planen“ angenommen');
  await page.waitForFunction(() => /Plan bereit/.test(document.querySelector('#wdetail .wd-head .pill')?.textContent || ''), null, {timeout: 20000}).catch(() => {});
  check(/Plan bereit/.test(await page.textContent('#wdetail .wd-head .pill')), 'Planmodus: Zustand „Plan bereit“');
  check(/noch nichts geändert/i.test(await page.textContent('#wdetail .bubble.agent.plan').catch(() => '')), 'Plan als eigene Blase');
  check(await page.isVisible('#wdetail button:has-text("Plan umsetzen")'), 'Knopf „Plan umsetzen“');
  check(!(await page.isVisible('#wdetail button:has-text("Übernehmen")')), 'Im Planmodus noch kein „Übernehmen“');
  await page.fill('#wdetail .composer textarea', 'Bitte mit Test');
  await page.click('#wdetail .composer button:has-text("Senden")');
  await page.waitForFunction(() => /Zusätzlich: Bitte mit Test/.test(document.querySelector('#wdetail .bubble.agent.plan')?.textContent || ''), null, {timeout: 20000}).catch(() => {});
  check(/Zusätzlich: Bitte mit Test/.test(await page.textContent('#wdetail .bubble.agent.plan').catch(() => '')), 'Plan ändern ergibt neuen Plan');
  check(await page.$$eval('#wdetail .bubble.me', (l) => l.some((b) => /Planänderung/i.test(b.textContent))), 'Planänderung als eigene Blase');
  await shot('ui_werkstatt_plan');
  await page.click('#wdetail button:has-text("Plan umsetzen")');
  await page.waitForFunction(() => /bereit/.test(document.querySelector('#wdetail .wd-head .pill')?.textContent || '') && !/Plan/.test(document.querySelector('#wdetail .wd-head .pill')?.textContent || ''), null, {timeout: 30000}).catch(() => {});
  check(/^bereit$/.test((await page.textContent('#wdetail .wd-head .pill')).trim()), 'Nach „Plan umsetzen“ bis „bereit“');
  check(await page.isVisible('#wdetail details.bubble.plan'), 'Freigegebener Plan bleibt im Gespräch');
  await page.evaluate(() => { document.querySelector('#wplan').checked = false; });
  // Liste als eigene Ansicht: volle Breite, Gruppen, Filter, Adresse #werkstatt/<id>
  check(/^#werkstatt\/\d+$/.test(await page.evaluate(() => location.hash)), 'Auftrag hat eigene Adresse #werkstatt/<id>');
  check(!(await page.isVisible('.werk-list')), 'Auftrag ersetzt die Liste');
  await page.goBack(); await page.waitForTimeout(400);
  check(await page.isVisible('.werk-list') && !(await page.isVisible('#wdetail')), 'Zurück-Taste führt zur Liste');
  check(await page.evaluate(() => document.querySelector('#wtasks').getBoundingClientRect().width > 900), 'Liste nutzt die Breite');
  check(await page.evaluate(() => { const l = document.querySelector('.wnew-bar .check'); return l.getBoundingClientRect().height <= 30; }), '„Erst planen“ in einer Zeile');
  check(await page.evaluate(() => [...document.querySelectorAll('#wtasks .wrow .title')].filter((t) => t.offsetParent).every((t) => t.scrollWidth <= t.clientWidth + 1)), 'Titel nicht abgeschnitten');
  check(/braucht dich/i.test(await page.$$eval('#wtasks .wgroup h3', (l) => l.map((x) => x.textContent).join('|'))), 'Gruppe „Braucht dich“');
  await page.click('#wfilt button[data-f="offen"]');
  check(await page.evaluate(() => [...document.querySelectorAll('#wtasks .wrow .pill')].every((p) => !/übernommen|verworfen|fehlgeschlagen/.test(p.textContent))), 'Filter „Offen“');
  await page.click('#wfilt button[data-f="alle"]');
  await page.reload(); await page.waitForTimeout(800);
  await page.evaluate((id) => { location.hash = '#werkstatt/' + id; }, firstTask);
  await page.reload(); await page.waitForTimeout(1200);
  check(await page.evaluate((id) => wsel === String(id) && document.querySelector('#wdetail').offsetParent !== null, firstTask), 'Neu laden mit #werkstatt/<id> öffnet den Auftrag');
  await page.evaluate((id) => wopen(id), firstTask);
  await page.waitForFunction((id) => wsel === id && /bereit/.test(document.querySelector('#wdetail .wd-head .pill')?.textContent || ''), firstTask, {timeout: 8000}).catch(() => {});
  // Breiter Bildschirm: Werkstatt nutzt die ganze Breite
  await page.setViewportSize({width: 1920, height: 1080});
  await page.waitForTimeout(300);
  check(await page.evaluate(() => { const r = document.querySelector('#wdetail').getBoundingClientRect(); return r.width > 1100 && window.innerWidth - r.right <= 80; }), 'Werkstatt nutzt bei 1920 px die ganze Breite');
  await page.setViewportSize({width: 1440, height: 900});
  await page.evaluate(() => wload());
  await page.waitForSelector('#wdetail button:has-text("Übernehmen")', {timeout: 8000}).catch(() => {});
  await page.click('#wdetail .wd-tabs button:has-text("Änderungen")').catch(() => {});
  await page.click('#wdetail button:has-text("Übernehmen")');
  check(await page.isVisible('#dlg'), 'Übernehmen fragt nach');
  await page.click('#dlg-ok');
  await page.waitForFunction(() => /übernommen/.test(document.querySelector('#wdetail .wd-head .pill')?.textContent || ''), null, {timeout: 20000}).catch(() => {});
  check(/übernommen/.test(await page.textContent('#wdetail .wd-head .pill')), 'Auftrag übernommen');
  // Liste: Erledigte als eingeklappte Gruppe, Filter „Erledigt“
  await page.click('#wdetail .wback'); await page.waitForTimeout(400);
  check(await page.evaluate(() => { const d = document.querySelector('#wtasks details.wdone'); return d && !d.open; }), 'Erledigte eingeklappt');
  await shot('ui_werkstatt_liste');
  await page.click('#wfilt button[data-f="erledigt"]');
  check(await page.evaluate(() => { const p = [...document.querySelectorAll('#wtasks .wrow .pill')]; return p.length > 0 && p.every((x) => /übernommen|verworfen/.test(x.textContent)); }), 'Filter „Erledigt“');
  await page.click('#wfilt button[data-f="alle"]');

  // Inhalte → Mitteilungen: Kanäle aus OpenWebUI, Auswahl speichern, Abruf
  // Ausgangszustand selbst herstellen (kein Kanal gewählt), damit der Test auch mit alten Hub-Daten gilt
  await fetch(base + 'api/inbox/settings', {method: 'PUT', headers: {...H, 'Content-Type': 'application/json'}, body: JSON.stringify({channel_ids: []})});
  await page.goto(base + '#inhalte/mitteilungen'); await page.waitForTimeout(800);
  await page.waitForSelector('#ib_channels input[value="ch-familie"]', {timeout: 8000}).catch(() => {});
  check(await page.isVisible('#ib_channels input[value="ch-familie"]'), 'Mitteilungen: Kanäle aus OpenWebUI');
  await page.click('label.switch:has(input[value="ch-familie"])');
  await page.click('#ib_save');
  check(await toast(/Gespeichert/), 'Mitteilungen: Kanalwahl gespeichert');
  const ibs = (await get('api/inbox')).settings || {};
  check((ibs.channel_ids || []).includes('ch-familie'), 'Hub kennt den gewählten Kanal');
  await page.click('#ib_poll');
  check(await toast(/Mitteilung|Nichts Neues/), 'Mitteilungen: „Jetzt abrufen“');
  await shot('ui_mitteilungen');

  // Gerät → Einstellungen: Zustand aus dem Bericht, Startbildschirm einstellen
  await page.request.post(base + 'api/device/report', {headers: {'Content-Type': 'application/json', 'X-OWUI-Ink': '1'},
    data: {version: '0.1.0', settings: {start_recent: 3, start_tiles: 31}, words: [],
           status: {battery: 73, charging: false, docked: false, wifi: 3, online: true, screen: 'reader', chat: '', book: 'Effi Briest', queued: false}}});
  await page.goto(base + '#geraet/einstellungen'); await page.reload(); await page.waitForTimeout(800);
  const dst = await page.textContent('#dstatus');
  check(/73 %/.test(dst) && /Lesemodus/.test(dst) && /Effi Briest/.test(dst), `Gerätezustand angezeigt (${dst.replace(/\s+/g, ' ').slice(0, 120)})`);
  await page.waitForFunction(() => /veraltet/.test(document.querySelector('#dstatus').textContent), null, {timeout: 15000}).catch(() => {});
  check(/0\.1\.0 · veraltet/.test(await page.textContent('#dstatus')), 'Warnung bei veralteter Firmware');
  // Akkuverlauf und Bildschirmbild
  await page.request.post(base + 'api/device/report', {headers: {'Content-Type': 'application/json', 'X-OWUI-Ink': '1'},
    data: {version: '0.1.0', settings: {start_recent: 3, start_tiles: 31}, words: [], status: {battery: 70, online: true, screen: 'reader', book: 'Effi Briest', queued: 2,
             update: {failed: '0.2.0', reason: 'rollback', from: '0.0.9'}, ma: -85, mv: 3912, power: 'idle',
             usage: [['active', 140, 900], ['standby', 4, 3600]]}}});
  await page.reload(); await page.waitForTimeout(800);
  check(await page.locator('#dbat svg polyline').count() === 1, 'Akkuverlauf als Linie');
  {
    const t = await page.textContent('#dstatus');
    check(/85 mA/.test(t) && /3,91 V/.test(t) && /Licht aus, in Ruhe/.test(t), `Strom, Spannung und Energiezustand (${t.replace(/\s+/g, ' ').slice(0, 160)})`);
    await page.waitForSelector('#dusage:not([hidden])', {timeout: 5000}).catch(() => {});
    const u = await page.textContent('#dusage');
    check(/in Bedienung\s*140 mA/.test(u) && /Standby\s*4 mA/.test(u), `Verbrauch je Zustand (${u.replace(/\s+/g, ' ')})`);
  }
  check(/2 Fragen warten/.test(await page.textContent('#dstatus')), 'Warteschlange mit Anzahl');
  {
    const t = await page.textContent('#dstatus');
    check(/0\.2\.0 fehlgeschlagen – nach dem Neustart zurück/.test(t) && /von 0\.0\.9/.test(t), 'Update-Stand des Geräts (Fehlschlag, aktualisiert von)');
  }
  check(await page.locator('#devselw').isHidden(), 'Geräteauswahl nur bei mehreren Geräten');
  await page.click('#dshot');
  check(await toast(/Angefordert/), 'Bildschirmbild angefordert');
  const rep = await page.request.post(base + 'api/device/report', {headers: {'Content-Type': 'application/json', 'X-OWUI-Ink': '1'},
    data: {version: '0.1.0', settings: {}, words: []}});
  check((await rep.json()).snapshot === true, 'Gerät erfährt von der Anforderung');
  const up = await page.request.post(base + 'api/device/snapshot', {headers: {'Content-Type': 'application/x-owui-gray4', 'X-OWUI-Ink': '1', 'X-Width': '4', 'X-Height': '2'},
    data: Buffer.from([6, 15, 2, 0])});
  check(up.ok(), 'Gerät schickt das Bild');
  await page.reload(); await page.waitForTimeout(800);
  check(await page.locator('#dshot-img').isVisible(), 'Bildschirmbild im Hub zu sehen');
  await page.click('#s_start_tiles label.switch:has(input[data-bit="1"])');
  await page.selectOption('#s_start_recent', '1');
  await page.click('#dsave');
  check(await toast(/Gesendet/), 'Startbildschirm gesendet');
  const dset = (await get('api/device/settings')).settings || {};
  check(dset.start_tiles === 30 && dset.start_recent === 1, `Hub kennt die Start-Einstellung (${JSON.stringify(dset)})`);
  await shot('ui_geraet_start');

  // Eigene Wörter: gruppiert nach Häufigkeit bzw. Buchstaben, Zähler bleibt in seiner Box
  await page.request.post(base + 'api/device/report', {headers: {'Content-Type': 'application/json', 'X-OWUI-Ink': '1'},
    data: {version: '0.20.1', pairs: 40, words: [['die', 8], ['wichtigsten', 8], ['heute', 5], ['mit', 3], ['Ärger', 2],
                                                ['Wetter', 1], ['besteigen', 1], ['zur', 1]]}});
  await page.goto(base + '#geraet/woerter'); await page.reload(); await page.waitForTimeout(800);
  let heads = await page.locator('#wlist .wgroup h3').allInnerTexts();
  check(heads.length === 3 && /oft/i.test(heads[0]) && /einmal/i.test(heads[2]), `Wörter nach Häufigkeit gruppiert (${heads.join(' | ')})`);
  const bb = await page.locator('#wcount').boundingBox();
  const fits = await page.locator('#wcount').evaluate((e) => e.scrollWidth <= e.clientWidth + 1 && e.scrollHeight <= e.clientHeight + 1);
  check(bb && bb.height <= 24 && fits, 'Zähler passt in seine Box');
  await shot('ui_woerter');
  await page.click('#wsort button[data-s="az"]');
  heads = await page.locator('#wlist .wgroup h3').allInnerTexts();
  const first = await page.locator('#wlist .chip').first().innerText();
  check(/^A/.test(heads[0]) && /^Ärger/.test(first), `A–Z mit Buchstaben (${heads.join(' | ')})`);
  await shot('ui_woerter_az');

  // Handy: Leiste unten, Werkstatt-Detail als eigene Ansicht
  await page.setViewportSize({width: 390, height: 844});
  await page.goto(base + '#werkstatt'); await page.reload(); await page.waitForTimeout(1000);
  const bar = await page.locator('aside.side').boundingBox();
  check(bar && bar.y > 700, 'Handy: Navigation als Leiste unten');
  await page.click('#wtasks .item >> visible=true');
  await page.waitForSelector('#wdetail .wback');
  check(!(await page.isVisible('.werk-list')), 'Handy: Detail ersetzt die Liste');
  await shot('ui_handy_werkstatt');
  await page.click('#wdetail .wback'); await page.waitForTimeout(300);
  check(await page.isVisible('.werk-list'), 'Handy: „← Aufträge“ zurück zur Liste');

  // Saubere Seite
  const dup = await page.evaluate(() => { const ids = [...document.querySelectorAll('[id]')].map((e) => e.id); return ids.filter((x, i) => ids.indexOf(x) !== i); });
  check(dup.length === 0, `keine doppelten IDs ${dup.join(', ')}`);
  check(errors.length === 0, `keine Fehler in der Browser-Konsole ${errors.join(' | ')}`);

  await browser.close();
  console.log(failed ? `${failed} Prüfung(en) fehlgeschlagen` : 'Alle Prüfungen bestanden');
  process.exit(failed ? 1 : 0);
})().catch((e) => { console.error(e); process.exit(1); });
