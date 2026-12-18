// End-to-End-Test des virtuellen Geräts: Hub + Mock-OpenWebUI + Chromium mit Fake-Mikrofon.
//   node web/device/tests/e2e.cjs http://127.0.0.1:8810/device/ [screenshot-ordner]
// Prüft: Start lädt Assistenten · Touch öffnet die Tastatur · Text senden → Antwort mit Quellen,
// Vorschlägen und gespeichertem Chat · Sprechtaste → Transkript → Antwort · Fehler-Szenario.
const {chromium} = require('playwright');
const fs = require('fs');

const url = process.argv[2] || 'http://127.0.0.1:8810/device/';
const out = process.argv[3];
const mockUrl = process.env.MOCK_OWUI_URL || 'http://127.0.0.1:9200';
let failed = 0;
function check(cond, what) {
  console.log(`${cond ? 'OK  ' : 'FEHLER'} ${what}`);
  if (!cond) failed++;
}

(async () => {
  const browser = await chromium.launch({args: ['--use-fake-device-for-media-stream', '--use-fake-ui-for-media-stream',
                                                '--autoplay-policy=no-user-gesture-required']});
  const ctx = await browser.newContext({viewport: {width: 1280, height: 1300}, permissions: ['microphone'], locale: 'de-DE'});
  const page = await ctx.newPage();
  try { await (await fetch(mockUrl + '/mock/reset')).json(); } catch (e) { console.log('Hinweis: Mock nicht zurückgesetzt'); }
  const errors = [];
  page.on('pageerror', (e) => errors.push(e.message));
  page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
  const shot = async (name) => {
    if (!out) return;
    await page.waitForTimeout(450);  // Blink-Animation eines Vollrefreshs abwarten
    await page.locator('#screen').screenshot({path: `${out}/${name}.png`});
  };
  const state = () => page.evaluate(() => window.owuiDevice.state());
  const waitFor = async (fn, what, ms = 15000) => {
    const t0 = Date.now();
    for (;;) {
      const s = await state();
      if (fn(s)) return s;
      if (Date.now() - t0 > ms) { check(false, `${what} (Zeitüberschreitung, Zustand ${JSON.stringify(s).slice(0, 400)})`); return s; }
      await page.waitForTimeout(100);
    }
  };
  // Wie waitFor, aber ohne Fehler bei Zeitüberschreitung (für Wiederholungen); null bei Zeitüberschreitung
  const poll = async (fn, ms) => {
    const t0 = Date.now();
    for (;;) {
      const s = await state();
      if (fn(s)) return s;
      if (Date.now() - t0 > ms) return null;
      await page.waitForTimeout(100);
    }
  };
  // Buch aus der Bücherliste öffnen; der Hub liefert Liste und Darstellung asynchron, daher bis zu drei Versuche
  const openFirstBook = async (fn, what) => {
    for (let i = 0; i < 3; i++) {
      await page.evaluate(() => window.owuiDevice.show(17));
      if (!await poll((s) => s.screen === 'library' && s.books >= 1, 8000)) continue;
      await page.waitForTimeout(800 + 700 * i);  // neue Bücherliste abwarten
      await tap(200, 56 + 96 + 50);
      const s = await poll(fn, 8000);
      if (s) { check(true, what + (i ? ` (Versuch ${i + 1})` : '')); return s; }
    }
    return waitFor(fn, what, 100);
  };
  // Tippt auf eine Stelle des 684×1216-Displays
  const tap = async (x, y) => {
    const box = await page.locator('#screen').boundingBox();
    await page.mouse.click(box.x + x * box.width / 684, box.y + y * box.height / 1216);
  };
  const showBar = async (t) => {  // Leiste im Lesemodus: Mitte antippen, bis der Knopf t zu sehen ist
    for (let i = 0; i < 4; i++) {
      await page.waitForTimeout(400);
      if (await page.evaluate((t) => window.owuiDevice.findText(t), t)) return;
      await tap(342, 600);
    }
  };
  const tapText = async (t) => {  // auf einen sichtbaren Text tippen (Kacheln, Knöpfe)
    const at = await page.evaluate((t) => window.owuiDevice.findText(t), t);
    check(at !== null, `„${t}“ auf dem Bildschirm`);
    if (at) await tap(at.x, at.y);
  };

  if (out) fs.mkdirSync(out, {recursive: true});
  await page.goto(url);
  await page.waitForSelector('body[data-ready="1"]', {timeout: 20000});

  let s = await waitFor((s) => s.models > 0, 'Assistenten geladen');
  check(s.quick.length >= 3 && s.quick[0] === 'Nachrichten', `Schnellstart-Vorgaben: ${s.quick.join(', ')}`);
  check(s.model === 'Ink Assistant', `Assistent „${s.model}“ ausgewählt`);
  await shot('e2e_01_start');

  // Touch: Tastatur öffnen und wieder schließen
  await tap(99, 1152);
  s = await waitFor((s) => s.screen === 'keyboard', 'Tastatur per Touch geöffnet');
  await shot('e2e_02_tastatur');
  await tap(127, 104);
  await waitFor((s) => s.screen === 'conversation', 'Tastatur per Abbrechen geschlossen');

  // Text senden (Websuche an → Quellen)
  await page.check('#websearch');
  await page.evaluate(() => window.owuiDevice.submit('Wie wird das Wetter morgen?'));
  await waitFor((s) => s.tool === 'wetter', 'OpenWebUI meldet laufendes Werkzeug „wetter“', 5000);
  await waitFor((s) => s.status === 'Hole Wetter für Freiburg …', 'Statusmeldung des Werkzeugs angezeigt', 5000);
  await shot('e2e_03a_werkzeug');
  s = await waitFor((s) => s.state === 'Idle' && s.messages.length === 2 && s.follow_ups.length > 0 && s.chat_id,
                    'Antwort fertig, Vorschläge da, Chat gespeichert', 20000);
  const answer = s.messages[1] || {};
  check(answer.role === 'assistant' && answer.text.includes('Regenjacke'), 'Antworttext vollständig angekommen');
  check(answer.sources === 7, `Quellen der Websuche angezeigt (${answer.sources})`);
  s = await waitFor((s) => s.images >= 1, 'Bild aus der Antwort geladen', 8000);
  check(s.latency.first_token >= 0, `Erstes Token nach ${s.latency.first_token} ms`);
  check(s.latency.first_audio >= 0, `Erste Sprachausgabe nach ${s.latency.first_audio} ms`);
  await shot('e2e_03_antwort');

  // Quellen-Seite: alle Quellen mit Adresse, blättern, HOME führt zurück an dieselbe Stelle
  const pageBefore = s.page;
  await page.evaluate(() => window.owuiDevice.openSources());
  s = await waitFor((s) => s.screen === 'sources', 'Quellen-Seite geöffnet');
  await shot('e2e_03b_quellen');
  if (s.pages > 1) {
    await tap(612, 1168);  // ›
    s = await waitFor((s) => s.page === 2, 'Quellen-Seite weitergeblättert');
  }
  await page.keyboard.press('Escape');
  s = await waitFor((s) => s.screen === 'conversation', 'HOME schließt die Quellen-Seite');
  check(s.page === pageBefore, `Zurück auf derselben Seite (${s.page})`);

  // Sprechtaste: Fake-Mikrofon von Chromium (Piepton) → Mock-Transkript → Antwort
  await page.click('#mic');
  await page.waitForTimeout(300);
  const talk = page.locator('#talk');
  await talk.hover();
  await page.mouse.down();
  await waitFor((s) => s.state === 'Listening', 'Sprechtaste: hört zu', 3000);
  await shot('e2e_04_hoert_zu');
  await page.waitForTimeout(1200);
  await page.mouse.up();
  s = await waitFor((s) => s.state === 'Idle' && s.messages.length === 4, 'Sprachfrage beantwortet', 20000);
  check((s.messages[2] || {}).text === 'Wie wird das Wetter morgen in Freiburg?', 'Transkript als Frage übernommen');
  check(s.latency.transcript >= 0, `Transkript nach ${s.latency.transcript} ms`);
  // Frage oben auf einer neuen Seite; Antwortvorschläge dürfen schon auf die nächste Seite reichen
  check(s.pages > 1 && s.page >= 2, `Neue Frage auf frischer Seite (${s.page} / ${s.pages})`);
  await shot('e2e_05_sprachfrage');

  // Echte PC-Tastatur tippt in die Bildschirmtastatur, Enter sendet
  await tap(99, 1152);
  s = await waitFor((s) => s.screen === 'keyboard', 'Tastatur geöffnet');
  check(s.suggestions.length === 0, 'Leeres Feld: Antwortvorschläge statt Wortvorschlägen');
  // Wortvorschläge: „Wetter“ wurde aus der ersten Frage gelernt
  await page.keyboard.type('Wet');
  s = await waitFor((s) => s.suggestions.length > 0, 'Wortvorschläge beim Tippen');
  check(s.suggestions[0] === 'Wetter', `Erster Vorschlag „${s.suggestions[0]}“`);
  await shot('e2e_06a_wortvorschlag');
  await tap(120, 790);  // erster Vorschlag (Leiste direkt über der Tastatur)
  s = await waitFor((s) => s.kb_text === 'Wetter ', 'Vorschlag angetippt ersetzt das Wort');
  for (let i = 0; i < 7; ++i) await page.keyboard.press('Backspace');
  await waitFor((s) => s.kb_text === '', 'Feld wieder leer');
  await page.keyboard.type('Danke dir');
  await page.keyboard.press('Backspace');
  await page.keyboard.press('Backspace');
  await page.keyboard.press('Backspace');
  await page.keyboard.press('Backspace');
  await shot('e2e_06_pc_tastatur');
  await page.keyboard.press('Enter');
  s = await waitFor((s) => s.state === 'Idle' && s.messages.length === 6, 'Mit Enter gesendet und beantwortet', 20000);
  check((s.messages[4] || {}).text === 'Danke', `PC-Tastatur getippt: „${(s.messages[4] || {}).text}“`);

  // Verlauf: Chats öffnen, alten Chat laden, weiterreden
  await tap(585, 1152);
  await waitFor((s) => s.screen === 'chats', 'Chat-Liste geöffnet');
  await page.waitForTimeout(400);
  await shot('e2e_07_chats');
  await tap(342, 277);
  // Der Mock merkt sich Fortsetzungen (wie OpenWebUI) – bei wiederholtem Lauf ist der Chat länger.
  s = await waitFor((s) => s.chat_id === 'chat-dresden' && s.messages.length >= 2 && s.messages.length % 2 === 0,
                    'Alten Chat geöffnet');
  const opened = s.messages.length;
  check(/1994/.test((s.messages[1] || {}).text || ''), 'Alte Antwort angezeigt');
  await page.evaluate(() => window.owuiDevice.submit('Und wer hat das bezahlt?'));
  s = await waitFor((s) => s.state === 'Idle' && s.messages.length === opened + 2, 'Im alten Chat weitergeredet', 20000);
  check(s.chat_id === 'chat-dresden', 'Antwort im selben Chat gespeichert');
  await shot('e2e_08_chat_weiter');

  // Derselbe Chat geht in der Weboberfläche weiter → am Gerät „Aktualisieren“ holt den Stand (still)
  const cont = (q, a, done) => fetch(mockUrl + '/mock/continue?chat=chat-dresden&q=' + encodeURIComponent(q) +
                                     '&a=' + encodeURIComponent(a) + '&done=' + (done ? 1 : 0));
  await cont('Wie hoch ist die Kuppel?', 'Die Kuppel', false);
  await tapText('Aktualisieren');
  s = await waitFor((s) => s.messages.length === opened + 4, 'Weiterführung aus der Weboberfläche nachgeladen');
  check((s.messages[opened + 2] || {}).text === 'Wie hoch ist die Kuppel?', 'Frage aus der Weboberfläche angezeigt');
  check(s.state === 'Idle', 'Nachgeladene Antwort wird nur angezeigt (kein Vorlesen)');
  check(await page.evaluate(() => window.owuiDevice.findText('Läuft noch im Web …') !== null),
        'Hinweis: Antwort läuft noch');
  await shot('e2e_08b_chat_nachgeladen');
  await cont('', 'Die Kuppel ist 91 Meter hoch.', true);
  await tapText('Aktualisieren');
  s = await waitFor((s) => /91 Meter/.test((s.messages[opened + 3] || {}).text || ''), 'Fertige Antwort nachgeladen');

  // Schnellstart-Kacheln im Hub speichern → Gerät übernimmt sie → Kachel antippen
  const put = await page.evaluate(async () => (await fetch('../api/device/quick', {method: 'PUT',
    headers: {'Content-Type': 'application/json', 'X-OWUI-Ink': '1'},
    body: JSON.stringify({actions: [{label: 'Bundesliga', prompt: 'Wie hat der SC Freiburg gespielt?', web: true},
                                    {label: 'Übersetzen', prompt: 'Übersetze ins Englische: ', edit: true}]})})).status);
  check(put === 200, 'Kacheln im Hub gespeichert');
  await page.uncheck('#websearch');  // Websuche muss von der Kachel kommen
  await page.reload();
  await page.waitForSelector('body[data-ready="1"]', {timeout: 20000});
  s = await waitFor((s) => s.models > 0 && s.quick[0] === 'Bundesliga', 'Gerät hat die Kacheln aus dem Hub');
  await shot('e2e_09_kacheln');
  await tapText('Bundesliga');  // erste Kachel
  s = await waitFor((s) => s.state === 'Idle' && s.messages.length === 2, 'Kachel stellt die Frage', 20000);
  check((s.messages[0] || {}).text === 'Wie hat der SC Freiburg gespielt?' && s.messages[1].sources === 7,
        'Frage der Kachel mit Websuche gesendet');
  await page.evaluate(() => fetch('../api/device/quick', {method: 'PUT',
    headers: {'Content-Type': 'application/json', 'X-OWUI-Ink': '1'}, body: '{"actions":null}'}));

  // Fehler-Szenario: Schlüssel ungültig
  await page.click('details:has(#fault) summary');  // „Fehler durchspielen“ ist anfangs zugeklappt
  await page.selectOption('#fault', 'badkey');
  await page.evaluate(() => window.owuiDevice.submit('Hallo?'));
  s = await waitFor((s) => s.error, 'Fehler wird angezeigt');
  check(s.error && /Schlüssel/.test(s.error.text), `Fehlertext „${s.error && s.error.text}“`);
  await shot('e2e_10_fehler');

  // Vorlesen am Gerät umschalten (Lautsprecher in der Statusleiste) → Häkchen im Hub zieht mit
  await page.selectOption('#fault', '');
  const before = (await state()).speech;
  await tap(375, 26);
  s = await waitFor((s) => s.speech === !before, 'Vorlesen am Gerät umgeschaltet');
  await page.waitForTimeout(300);
  check(await page.isChecked('#speech') === s.speech, 'Häkchen „Vorlesen“ im Hub folgt dem Gerät');
  await tap(375, 26);
  await waitFor((s) => s.speech === before, 'Vorlesen wieder zurückgeschaltet');

  // Hardwaretasten: Lautstärke, Licht, Schnelleinstellungen, Standby, Ausschalten-Menü, Blättern
  const hold = async (sel, ms) => {
    const b = page.locator(sel);
    await b.dispatchEvent('pointerdown');
    await page.waitForTimeout(ms);
    await b.dispatchEvent('pointerup');
  };
  const vol0 = (await state()).volume;
  await hold('.hw[data-key="4"]', 50);
  s = await waitFor((s) => s.volume === Math.min(100, vol0 + 10), 'Lauter-Taste erhöht die Lautstärke');
  check(s.volume === Math.min(100, vol0 + 10), `Lautstärke ${vol0} → ${s.volume} %`);
  const light0 = (await state()).light_setting;
  await hold('.hw[data-key="5"]', 900);  // halten: Licht dunkler
  s = await waitFor((s) => s.light_setting < light0 || light0 === 0, 'Leiser halten dimmt das Licht');
  check(s.volume === Math.min(100, vol0 + 10), 'Halten ändert nur das Licht, nicht die Lautstärke');
  await page.keyboard.down('Escape');
  await page.waitForTimeout(900);
  await page.keyboard.up('Escape');
  s = await waitFor((s) => s.quick_open, 'Esc halten öffnet die Schnelleinstellungen');
  await shot('e2e_11_schnelleinstellungen');
  await page.keyboard.press('Escape');
  s = await waitFor((s) => !s.quick_open, 'Esc schließt die Schnelleinstellungen');
  await hold('.hw[data-key="6"]', 50);
  s = await waitFor((s) => s.screen === 'sleep', 'POWER kurz: Standby');
  check(s.power && s.power.mode === 'standby', `Energiezustand Standby an die Plattform (${JSON.stringify(s.power)})`);
  check(/Standby/.test(await page.textContent('#devstate')), 'Hinweis „Standby“ unter dem Gerät');
  await hold('.hw[data-key="6"]', 50);
  s = await waitFor((s) => s.screen !== 'sleep', 'POWER weckt wieder auf');
  s = await waitFor((s) => s.power && s.power.mode === 'active', 'nach dem Aufwecken wieder voller Takt');
  await hold('.hw[data-key="6"]', 2300);
  s = await waitFor((s) => s.screen === 'power', 'POWER 2 s halten: Ausschalten-Menü');
  await page.keyboard.press('Escape');
  await page.evaluate(() => window.owuiDevice.show(9));  // Einstellungen
  s = await waitFor((s) => s.screen === 'settings' && s.pages >= 2, 'Einstellungen mit mehreren Seiten');
  await shot('e2e_12_einstellungen');
  await hold('.bezel-keys .hw[data-key="3"]', 50);  // › weiter
  s = await waitFor((s) => s.page === 2, 'Taste › blättert vorwärts');
  await hold('.bezel-keys .hw[data-key="2"]', 50);  // ‹ zurück
  s = await waitFor((s) => s.page === 1, 'Taste ‹ blättert zurück');
  await page.keyboard.press('Escape');
  s = await waitFor((s) => s.screen === 'conversation', 'HOME schließt die Einstellungen');

  // Meeting: neuer Chat → Kachel „Meeting“ → aufnehmen → beenden → zusammenfassen
  await tap(585, 1152);
  await waitFor((s) => s.screen === 'chats', 'Chat-Liste für neuen Chat');
  await tap(342, 200);
  s = await waitFor((s) => s.screen === 'conversation' && s.messages.length === 0, 'Neuer leerer Chat');
  await page.waitForTimeout(300);
  await tapText('Meeting');  // Kachel unter „Funktionen“
  s = await waitFor((s) => s.screen === 'meeting' && s.meeting.active, 'Meeting-Aufnahme gestartet');
  await page.waitForTimeout(2500);
  await shot('e2e_11_meeting');
  await tap(506, 1152);
  s = await waitFor((s) => s.meeting.finished && s.meeting.segments >= 1 && s.meeting.done === s.meeting.segments,
                    'Meeting beendet und transkribiert', 10000);
  await page.waitForTimeout(400);
  await shot('e2e_12_meeting_ende');
  await tap(506, 1152);
  s = await waitFor((s) => s.screen === 'conversation' && s.state === 'Idle' && s.messages.length === 2 &&
                    !s.messages[1].streaming, 'Zusammenfassung angekommen', 20000);
  check(/Meeting/.test(s.messages[0].text) && !/Freiburg/.test(s.messages[0].text), `Anzeige: „${s.messages[0].text}“`);

  // Abgleich mit dem Hub: Einstellungen aus der Ferne, eigene Wörter ansehen und vergessen
  const hub = url.replace(/device\/?$/, '');
  const H = {'Content-Type': 'application/json', 'X-OWUI-Ink': '1'};
  let r = await page.request.put(hub + 'api/device/settings', {headers: H, data: {light: 70, font: 2}});
  check(r.ok(), 'Hub: Einstellungen gespeichert');
  await page.evaluate(() => window.owuiDevice.syncHub());
  s = await waitFor((s) => s.font === 2 && s.light_setting === 70, 'Gerät übernimmt Licht und Schrift aus dem Hub');
  await shot('e2e_13_hub_einstellungen');
  let rep = await (await page.request.get(hub + 'api/device/report')).json();
  check(rep.seen && rep.settings.font === 2 && rep.words.some((w) => w[0] === 'Freiburg'),
        `Hub sieht Gerätestand und eigene Wörter (${(rep.words || []).length} Wörter, ${rep.pairs} Wortfolgen)`);
  check(rep.settings.model === 'ink-assistant', `Hub sieht den gewählten Assistenten (${rep.settings.model})`);
  r = await page.request.post(hub + 'api/device/words/forget', {headers: H, data: {words: ['Freiburg']}});
  rep = await (await page.request.get(hub + 'api/device/report')).json();
  check(rep.pending === 1 && !rep.words.some((w) => w[0] === 'Freiburg'), 'Hub: Wort zum Vergessen vorgemerkt');
  await page.evaluate(() => window.owuiDevice.syncHub());
  await page.evaluate(() => window.owuiDevice.syncHub());
  rep = await (await page.request.get(hub + 'api/device/report')).json();
  check(rep.pending === 0 && !rep.words.some((w) => w[0] === 'Freiburg') && rep.words.length > 0,
        'Gerät hat „Freiburg“ vergessen, andere Wörter bleiben');
  // am Gerät geändert: bleibt, bis der Hub wieder etwas setzt
  await page.evaluate(() => window.owuiDevice.syncHub());
  s = await state();
  check(s.font === 2, 'gleicher Stand im Hub ändert nichts');
  await page.request.put(hub + 'api/device/settings', {headers: H, data: {font: 1}});
  await page.evaluate(() => window.owuiDevice.syncHub());
  s = await waitFor((s) => s.font === 1 && s.light_setting === 70, 'Teiländerung aus dem Hub, Licht bleibt');
  const dset = await (await page.request.get(hub + 'api/device/settings')).json();
  check(dset.settings.model === 'ink-assistant', 'Hub behält den Assistenten des Geräts bei einer Teiländerung');
  // Standard-Assistent aus dem Hub: im laufenden Gespräch erst beim nächsten neuen Chat
  await page.request.put(hub + 'api/device/settings', {headers: H, data: {model: 'mock-llm'}});
  await page.evaluate(() => window.owuiDevice.syncHub());
  s = await state();
  check(s.model === 'Ink Assistant', 'Laufendes Gespräch behält seinen Assistenten');
  await page.request.put(hub + 'api/device/settings', {headers: H, data: {model: 'ink-assistant'}});
  await page.evaluate(() => window.owuiDevice.syncHub());

  // Verlauf: anpinnen, suchen, löschen
  await page.evaluate(() => window.owuiDevice.show(6));
  s = await waitFor((s) => s.screen === 'chats' && s.chats.length >= 3 && !s.loading, 'Chat-Liste geladen');
  await page.evaluate(() => window.owuiDevice.pinChat('chat-reise'));
  s = await waitFor((s) => s.chats[0] && s.chats[0].id === 'chat-reise' && s.chats[0].pinned, 'Angepinnter Chat steht oben');
  await page.evaluate(() => window.owuiDevice.show(6));  // neu laden: kommt aus /chats/pinned
  s = await waitFor((s) => !s.loading && s.chats[0] && s.chats[0].id === 'chat-reise' && s.chats.filter((c) => c.id === 'chat-reise').length === 1,
                    'nach Neuladen weiter oben, nicht doppelt');
  await shot('e2e_14_chats_angepinnt');
  await page.evaluate(() => window.owuiDevice.searchChats('Nightjet'));
  s = await waitFor((s) => s.chat_query === 'Nightjet' && !s.loading, 'Suche fertig');
  check(s.chats.length === 1 && s.chats[0].id === 'chat-reise', `Suche findet den Inhalt (${s.chats.map((c) => c.title)})`);
  await shot('e2e_15_chat_suche');
  await page.evaluate(() => window.owuiDevice.searchChats(''));
  s = await waitFor((s) => s.chat_query === '' && !s.loading && s.chats.length >= 3, 'zurück zur ganzen Liste');
  await page.evaluate(() => window.owuiDevice.deleteChat('chat-rezept'));
  s = await waitFor((s) => !s.chats.some((c) => c.id === 'chat-rezept'), 'Chat gelöscht');
  await page.evaluate(() => window.owuiDevice.show(6));
  s = await waitFor((s) => !s.loading && s.chats.length >= 2, 'Liste neu geladen');
  check(!s.chats.some((c) => c.id === 'chat-rezept'), 'gelöschter Chat bleibt weg');
  await page.evaluate(() => window.owuiDevice.pinChat('chat-reise'));
  s = await waitFor((s) => s.chats.some((c) => c.id === 'chat-reise' && !c.pinned), 'Lösen');

  // Notizen aus OpenWebUI
  await page.evaluate(() => window.owuiDevice.show(15));
  s = await waitFor((s) => s.screen === 'notes' && s.notes.length >= 2, 'Notizen geladen');
  check(s.notes[0].pinned && s.notes[0].title === 'Einkauf Samstag', 'angepinnte Notiz oben');
  await page.evaluate(() => window.owuiDevice.saveNote('Notiz aus dem Test: Fahrrad ölen'));
  s = await waitFor((s) => s.notes.some((n) => n.title === 'Notiz aus dem Test: Fahrrad ölen'), 'Notiz gespeichert');
  await shot('e2e_16_notizen');
  await page.evaluate(() => window.owuiDevice.submit('Notiz: Milch kaufen'));
  s = await waitFor((s) => s.notes.some((n) => n.title === 'Milch kaufen'), '„Notiz: …“ gespeichert statt gefragt');

  // Erinnerung per Text (ohne Modell), Uhr vorspulen: Karte erscheint, „Erledigt“ schließt sie
  await page.evaluate(() => window.owuiDevice.show(0));
  const remBefore = s.reminders.items;
  await page.evaluate(() => window.owuiDevice.submit('Erinnere mich in 1 Minute an Tee'));
  s = await waitFor((s) => s.reminders.items === remBefore + 1, 'Erinnerung angelegt');
  check(s.reminders.due === '', 'Erinnerung noch nicht fällig');
  await page.evaluate(() => window.owuiDevice.advanceClock(90));
  s = await waitFor((s) => s.reminders.due === 'Tee', 'Erinnerung nach vorgespulter Uhr fällig');
  await page.waitForTimeout(300);
  await shot('e2e_16b_erinnerung');
  await tapText('Erledigt');
  s = await waitFor((s) => s.reminders.due === '' && s.reminders.items === remBefore, 'Erinnerung erledigt');

  // Diagnose: Audio testen (Ton) und Rahmentasten messen
  await page.evaluate(() => window.owuiDevice.show(21));
  s = await waitFor((s) => s.screen === 'audio_test', 'Audio-Test geöffnet');
  const clipsBefore = s.audio.enqueued;
  await tapText('Ton abspielen');
  s = await waitFor((s) => s.audio.enqueued === clipsBefore + 1, 'Testton abgespielt');
  await shot('e2e_16c_audiotest');
  await page.evaluate(() => { window.owuiDevice.edgeTouch(120, 1610); window.owuiDevice.edgeTouch(560, 1612); });
  await page.evaluate(() => window.owuiDevice.show(22));
  s = await waitFor((s) => s.screen === 'edge_keys' && s.edge_touches === 2, 'Rahmentasten gemessen');
  check(await page.evaluate(() => window.owuiDevice.findText('x 560   y 1612') !== null), 'Messpunkt angezeigt');
  await shot('e2e_16d_rahmentasten');
  await page.evaluate(() => window.owuiDevice.show(0));

  // Foto vom Handy (über die Hub-Seite) geht mit der nächsten Frage mit
  const hubBase = new URL('../', url).href;
  const photoOk = await page.evaluate(async (base) => {
    const c = new OffscreenCanvas(320, 240);
    const g = c.getContext('2d');
    g.fillStyle = '#eee'; g.fillRect(0, 0, 320, 240);
    g.fillStyle = '#2a6'; g.beginPath(); g.arc(160, 100, 60, 0, 7); g.fill();
    const blob = await c.convertToBlob({type: 'image/png'});
    const r = await fetch(base + 'api/device/photo', {method: 'POST', headers: {'Content-Type': 'image/png', 'X-OWUI-Ink': '1'}, body: blob});
    return r.ok;
  }, hubBase);
  check(photoOk, 'Foto im Hub angenommen');
  await page.evaluate(() => window.owuiDevice.show(0));
  s = await waitFor((s) => s.photo, 'Foto am Gerät angekommen', 20000);
  await shot('e2e_17_foto');
  await page.evaluate(() => window.owuiDevice.submit('Was ist auf dem Bild?'));
  s = await waitFor((s) => s.state === 'Idle' && !s.photo, 'Frage mit Foto beantwortet', 30000);
  const last = await (await fetch(mockUrl + '/mock/last')).json();
  check(last.image === true, 'Bild ging als image_url an OpenWebUI');
  await shot('e2e_18_foto_antwort');

  // Bücher: EPUB im Hub hochladen, am Gerät lesen
  const epub = require('child_process').execFileSync('python3', [require('path').join(__dirname, '../../../hub/tests/make_sample_epub.py')]);
  let up = await fetch(hubBase + 'api/books', {method: 'POST', headers: {'Content-Type': 'application/epub+zip', 'X-Filename': 'effi.epub', 'X-OWUI-Ink': '1'}, body: epub});
  const book = await up.json();
  check(up.ok && book.chapters === 2, `EPUB umgewandelt (${JSON.stringify(book)})`);
  await page.evaluate(() => window.owuiDevice.show(17));
  s = await waitFor((s) => s.screen === 'library' && s.books >= 1, 'Bücher am Gerät');
  await shot('e2e_19_buecher');
  await tap(200, 56 + 96 + 50);
  s = await waitFor((s) => s.screen === 'reader' && s.chapter === 0 && s.chapter_chars > 500, 'Kapitel 1 geladen');
  await shot('e2e_20_buch');
  for (let i = 0; i < s.pages; i++) await page.keyboard.press('ArrowRight');
  s = await waitFor((s) => s.chapter === 1 && s.chapter_chars > 100, 'am Kapitelende ins zweite Kapitel');
  await fetch(hubBase + 'api/books/' + book.id, {method: 'DELETE', headers: {'X-OWUI-Ink': '1'}});

  // PDF als ganze Seiten: Seitenbilder kommen über hub:-Adressen vom Hub, Tippen rechts blättert
  const pdf = require('child_process').execFileSync('python3', ['-c',
    'import sys; sys.path.insert(0, sys.argv[1]); from pdf_sample import magazine_pdf; sys.stdout.buffer.write(magazine_pdf())',
    require('path').join(__dirname, '../../../hub/tests')]);
  up = await fetch(hubBase + 'api/books', {method: 'POST', headers: {'Content-Type': 'application/pdf', 'X-Filename': 'journal.pdf', 'X-OWUI-Ink': '1'}, body: pdf});
  const pbook = await up.json();
  check(up.ok, `PDF hochgeladen (${JSON.stringify(pbook)})`);
  up = await fetch(hubBase + 'api/books/' + pbook.id, {method: 'PATCH', headers: {'Content-Type': 'application/json', 'X-OWUI-Ink': '1'}, body: JSON.stringify({mode: 'seiten'})});
  check(up.ok, 'Darstellung „Seiten“ gesetzt');
  s = await openFirstBook((s) => s.screen === 'reader' && s.chapter_chars > 0 && s.pages === 3 && s.page === 1, 'Seitenansicht: Seite 1 von 3');
  const darkness = () => page.locator('#screen').evaluate((el) => {
    const c = el.tagName === 'CANVAS' ? el : el.querySelector('canvas');
    const d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data;
    let n = 0;
    for (let i = 0; i < d.length; i += 4) if (d[i] < 128) n++;
    return n / (d.length / 4);
  });
  let dark = 0;
  for (let t0 = Date.now(); Date.now() - t0 < 10000; ) {  // Seitenbild kommt nachträglich vom Hub
    dark = await darkness();
    if (dark > 0.01) break;
    await page.waitForTimeout(250);
  }
  await shot('e2e_21_pdf_seite');
  check(dark > 0.01, `Seitenbild gezeichnet (${(dark * 100).toFixed(1)} % dunkel)`);
  await tap(600, 600);
  s = await waitFor((s) => s.screen === 'reader' && s.page === 2, 'Tippen rechts: Seite 2');
  const reopen = async (mode, fn, what) => {
    await fetch(hubBase + 'api/books/' + pbook.id, {method: 'PATCH', headers: {'Content-Type': 'application/json', 'X-OWUI-Ink': '1'}, body: JSON.stringify({mode})});
    return openFirstBook(fn, what);
  };
  s = await reopen('quer', (s) => s.screen === 'reader' && s.chapter_chars > 0 && s.pages === 6, 'Quer: zwei Hälften je Seite');
  await page.waitForTimeout(1500);
  await shot('e2e_22_pdf_quer');
  s = await reopen('text', (s) => s.screen === 'reader' && s.chapter_chars > 500 && s.images >= 1, 'Text mit Abbildung');
  await page.waitForTimeout(1500);
  await shot('e2e_23_pdf_text');
  await fetch(hubBase + 'api/books/' + pbook.id, {method: 'DELETE', headers: {'X-OWUI-Ink': '1'}});

  // Mitteilungen: Morgen-Briefing (Automation) und Kanalnachricht sammelt der Hub, das Gerät zeigt sie
  const ink = {'Content-Type': 'application/json', 'X-OWUI-Ink': '1'};
  await fetch(hubBase + 'api/inbox/settings', {method: 'PUT', headers: ink, body: JSON.stringify({channel_ids: ['ch-familie']})});
  await fetch(hubBase + 'api/inbox/poll', {method: 'POST', headers: ink});  // Kanal zählt ab jetzt
  await fetch(mockUrl + '/mock/briefing');
  await fetch(mockUrl + '/mock/channel?from=Anna&text=' + encodeURIComponent('Kochst du heute? Ich bin um 18 Uhr da.'));
  const polled = await (await fetch(hubBase + 'api/inbox/poll', {method: 'POST', headers: ink})).json();
  check(polled.new >= 2, `Hub hat Briefing und Kanalnachricht (${JSON.stringify(polled)})`);
  await page.evaluate(() => window.owuiDevice.show(19));
  s = await waitFor((s) => s.screen === 'inbox' && s.inbox.unread >= 2, 'Mitteilungen am Gerät');
  const unread0 = s.inbox.unread;
  await shot('e2e_24_mitteilungen');
  await tapText('#familie');  // Annas Nachricht im Kanal
  s = await waitFor((s) => s.screen === 'reader' && s.inbox.unread === unread0 - 1, 'Kanalnachricht offen, gelesen');
  await showBar('Antworten');
  await tapText('Antworten');
  s = await waitFor((s) => s.screen === 'keyboard', 'Tastatur für die Antwort');
  await page.keyboard.type('Ja, ich koche');
  await page.keyboard.press('Enter');
  s = await waitFor((s) => s.screen === 'reader', 'zurück zur Nachricht');
  let posts = [];
  for (let i = 0; i < 20 && !posts.length; i++) {
    posts = await (await fetch(mockUrl + '/mock/posts')).json();
    if (!posts.length) await page.waitForTimeout(250);
  }
  check(posts.length === 1 && posts[0].content === 'Ja, ich koche' && posts[0].parent_id, `Antwort im Thread (${JSON.stringify(posts)})`);
  await page.evaluate(() => window.owuiDevice.show(19));
  s = await waitFor((s) => s.screen === 'inbox', 'Liste wieder offen');
  await page.waitForTimeout(500);
  await tapText('Morgen-Briefing');
  s = await waitFor((s) => s.screen === 'reader', 'Briefing offen');
  await shot('e2e_25_briefing');
  await showBar('Im Chat weiter');
  await tapText('Im Chat weiter');
  s = await waitFor((s) => s.screen === 'conversation' && String(s.chat_id).startsWith('chat-briefing'), 'Briefing-Chat geöffnet');

  // Werkstatt: Auftrag an den (nachgebauten) Coding-Agenten, live mitlesen, Vorschau, Übernehmen
  s = await waitFor((s) => s.workshop && s.workshop.available, 'Hub meldet die Werkstatt');
  await page.evaluate(() => window.owuiDevice.show(18));
  s = await waitFor((s) => s.screen === 'workshop', 'Werkstatt geöffnet');
  await shot('e2e_21_werkstatt');
  await tapText('+  Neuer Auftrag');
  s = await waitFor((s) => s.screen === 'keyboard', 'Tastatur für den Auftrag');
  await page.keyboard.type('Mache den Hinweis Halten zum Sprechen kurz');
  await page.keyboard.press('Enter');
  s = await waitFor((s) => s.screen === 'workshop' && s.workshop.task && s.workshop.task.state === 'bereit', 'Auftrag läuft durch bis bereit', 20000);
  check(s.workshop.task.preview, 'Vorschau bereit');
  await shot('e2e_22_werkstatt_bereit');
  const prev = await fetch(hubBase + 'vorschau/');
  check(prev.ok, 'Vorschau im Hub erreichbar');
  await tapText('Übernehmen');  // erster Tipp
  await page.waitForTimeout(300);
  await tapText('Nochmal tippen: übernehmen');  // zweiter Tipp
  s = await waitFor((s) => s.workshop.task && s.workshop.task.state === 'übernommen', 'Übernommen', 15000);
  check(/^0\.99\./.test(s.workshop.task.firmware), `neue Version gemeldet (${s.workshop.task.firmware})`);
  await shot('e2e_23_werkstatt_uebernommen');

  check(errors.length === 0, `keine Fehler in der Browser-Konsole${errors.length ? ': ' + errors.join(' | ') : ''}`);
  await browser.close();
  console.log(failed ? `${failed} Prüfung(en) fehlgeschlagen` : 'Alle Prüfungen bestanden');
  process.exit(failed ? 1 : 0);
})().catch((e) => { console.error(e); process.exit(2); });
