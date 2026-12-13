# Spätere Ideen – ausgearbeitet

Diese Erweiterungen waren im Konzept vorgesehen („Architektur vorbereitet“). **Stand 0.12.0:** Lesemodus, Notizen und
Fragen zu Fotos sind umgesetzt, dazu ein E-Book-Reader (Abschnitt 6); die Bedienung steht in `bedienung.md`. **Stand 0.13.0:**
Für Bluetooth-Tastatur und Aktivierungswort ist die Bedienlogik fertig und getestet (Tastenberichte, deutsche
Belegung, Freihand-Aufnahme mit Pausenerkennung). Es fehlen nur die Treiber auf der Hardware (`hardware.md`).
Jede Idee steht hier so weit ausgearbeitet, dass sie als eigenes Arbeitspaket umgesetzt werden kann:
was sie bringt, wie die Bedienung aussieht, wie sie technisch hineinpasst, was dafür fehlt und wo die
Risiken liegen. Die Reihenfolge ist ein Vorschlag nach Nutzen und Aufwand.

| # | Idee | Nutzen | Aufwand | braucht echte Hardware | Stand |
|---|---|---|---|---|---|
| 1 | Lesemodus für lange Texte | hoch | klein | nein | ✅ 0.12.0 |
| 2 | Notizen | hoch | mittel | nein | ✅ 0.12.0 |
| 3 | Fragen zu Fotos | mittel | mittel | nein (Foto kommt vom Handy) | ✅ 0.12.0 |
| 4 | Bluetooth-Tastatur | mittel | mittel | ja | 🟡 Logik 0.13.0, Treiber offen |
| 5 | Aktivierungswort | mittel | groß | ja | 🟡 Freihand 0.13.0, Erkennung offen |
| 6 | E-Book-Reader | hoch | mittel | nein (Umwandlung im Hub) | ✅ 0.12.0 |

---

## 1. Lesemodus für lange Texte

> **Umgesetzt in 0.12.0** (`ui/src/ui_reader.cc`). Abweichungen vom Plan: Zeilenabstand bleibt fest; Blättern durch
> Antippen der Ränder kam dazu; der Lesemodus zeigt auch Notizen und Buchkapitel.

**Wozu.** Lange Antworten (Zusammenfassungen, Rezepte, Artikel aus Kiwix, Meeting-Protokolle) liest man auf
E-Ink am liebsten wie ein Buch: ganze Seite Text, kein Rahmen, blättern mit den Tasten.

**Bedienung.**
- Unter jeder Antwort mit mehr als etwa zwei Bildschirmseiten steht „Lesen ›“. Antippen öffnet den Lesemodus.
- Der Bildschirm zeigt nur den Text, oben eine dünne Zeile mit Titel und „Seite 3 / 12“.
- ‹ › blättern, Halten springt an den Anfang oder ans Ende (wie heute), Wischen links/rechts blättert auch.
- HOME schließt den Lesemodus und landet wieder an der Stelle im Gespräch.
- Antippen der Seitenmitte zeigt kurz eine Leiste mit Schriftgröße (klein/normal/groß), Zeilenabstand und
  „Vorlesen ab hier“.
- Lesezeichen: Das Gerät merkt sich je Antwort die Seite und bietet beim nächsten Öffnen „Weiterlesen auf Seite 7“ an.

**Technik.**
- Neuer `Screen::Reader` in `ui/` und neue Datei `ui_reader.cc`. Er nutzt die bestehende Paginierung aus
  `markdown_blocks`, aber mit voller Breite und ohne Statusleiste. Der vorhandene `Pager` liefert die Seiten.
- Der Refresh-Planer bekommt beim Blättern `Quality` statt `Fast`, nach jeder 6. Seite einen Vollrefresh gegen
  Geisterbilder. Die Regel steht bereits in `eink_refresh` und braucht nur einen neuen Modus.
- Die Lesezeichen liegen im Storage unter `read:<message_id>` und werden nach 30 Tagen bzw. bei mehr als
  50 Einträgen aufgeräumt.
- „Vorlesen ab hier“ nutzt die satzweise TTS-Pipeline. Der Satzzerleger (`sentence_splitter`) beginnt dafür beim
  ersten Satz der Seite.

**Testbar ohne Gerät:** komplett im Simulator und im virtuellen Gerät (E2E: Antwort mit 3000 Wörtern, blättern,
Lesezeichen).

**Risiken:** Gering. Bilder und Tabellen in langen Antworten brauchen einen eigenen Seitenumbruch, damit sie
nicht zerschnitten werden.

---

## 2. Notizen

> **Umgesetzt in 0.12.0.** Abweichungen: Die Kachel heißt „Notizen“ (Liste) statt „Notiz“; neue Notizen werden getippt
> oder mit „Notiz: …“ gesprochen. Gespeichert wird `data.content.md` plus einfaches `html`; Zeitstempel kommen in
> Nanosekunden. Eine Abschalt-Option für „Notiz: …“ gibt es noch nicht.

**Wozu.** Gedanken festhalten, ohne eine Frage zu stellen: „Notiz: Reifenwechsel nächste Woche“, eine
Einkaufsliste, Ideen. Die Notizen sollen in OpenWebUI landen, damit man sie am PC wiederfindet und der
Assistent sie später nutzen kann.

**Bedienung.**
- Neue Kachel „Notiz“ im leeren Gespräch (wie „Meeting“) und ein Eintrag „Notizen“ in der Chat-Liste.
- Sprechen oder tippen; Diktieren funktioniert wie in der Tastatur. „Speichern“ legt die Notiz an.
- Mit Sprache: „Notiz: …“ am Satzanfang speichert direkt, ohne Antwort des Assistenten. Erkennt wird das
  im Kern, bevor die Frage gesendet wird; abschalten lässt es sich in den Einstellungen.
- Die Notizliste zeigt angepinnte Notizen zuerst und hat eine Suche wie der Chat-Verlauf.
- Aus einer Notiz heraus: „Mit Assistent besprechen“ öffnet einen neuen Chat mit der Notiz als Kontext.

**Technik.**
- OpenWebUI hat eine eigene Notiz-API (`/api/v1/notes/`):
  - `GET /`, `GET /pinned`, `GET /search` für die Liste;
  - `POST /create` mit `{title, data}` zum Anlegen;
  - `GET /{id}` für eine einzelne Notiz;
  - `GET /{id}/chat` für den Chat zur Notiz.
- Das Format des Inhalts in `data` muss vor der Umsetzung gegen die eigene Instanz geprüft werden
  (Markdown-Feld), ebenso das Recht `notes` des Benutzers. Fehlt es, zeigt das Gerät einen Hinweis mit
  Lösungsweg, wie bei STT/TTS.
- Im Kern kommen `NoteSummary` und `ParseNoteList` in `owui_protocol` hinzu, in `AppController`
  `LoadNotes/CreateNote/SearchNotes`; die Struktur entspricht der Chat-Liste aus 0.11.
- Der Hub-Proxy gibt `api/v1/notes/...` frei; das betrifft `DEVICE_PATHS` in `hub/app/main.py`.
- Ohne Netz liegt die Notiz in einer Warteschlange im Storage und wird nachgereicht, wie beim Meeting-Audio.

**Risiken:** Notizen sind in OpenWebUI je nach Version und Rechten abgeschaltet. Deshalb gilt: Versionscheck
beim Setup und als Rückfall ein Chat mit dem Titel „Notiz: …“.

---

## 3. Fragen zu Fotos

> **Umgesetzt in 0.12.0.** Abweichung: Der Hub lädt das Foto nicht nach OpenWebUI hoch, sondern gibt es als
> `data:`-URL (JPEG, 1024 px, ohne EXIF) an das Gerät; die Frage trägt das Bild als `image_url` und als `files` der
> Nutzernachricht. Das funktioniert unabhängig von Datei-Rechten und mit jeder Instanz, kostet aber einmal ~100–200 KB
> über das Netz. Das Gerät fragt den Hub alle 10 s nach einem neuen Foto. Kein Modellwechsel-Angebot: Ohne
> Vision-Fähigkeit kommt ein Hinweis.

**Wozu.** „Was steht auf diesem Schild?“, „Ist diese Pflanze giftig?“, „Fass dieses Dokument zusammen.“ Das
Gerät hat keine Kamera. Das Foto kommt deshalb vom Handy, die Frage stellt man am Gerät.

**Bedienung.**
- Im Hub gibt es eine Seite „Foto ans Gerät“. Sie ist für das Handy gemacht (Kamera-Upload per
  `<input type="file" accept="image/*" capture>`) und per QR-Code am Gerät erreichbar: Einstellungen → „Foto
  senden“.
- Das Foto erscheint am Gerät als Vorschau in Graustufen über der Tastatur, mit „Frage zum Foto …“.
  Sprechen oder tippen, senden.
- Die Antwort steht im Gespräch, das Foto als kleines Bild über der Frage (Antippen = Vollbild, wie heute).

**Technik.**
- Hub:
  - `POST /api/device/photo` nimmt das Bild an, verkleinert es (längste Seite 1568 px, JPEG 85), lädt es nach
    OpenWebUI hoch (`/api/v1/files/`) und merkt sich die Datei-ID.
  - Das Gerät fragt `GET /api/device/photo` ab, wie bei den Einstellungen aus der Ferne (`hub_sync`).
- Gerät: Die Frage geht wie heute über den nativen Ablauf; die Nutzernachricht bekommt `files` mit der Bild-ID.
  So macht es die OpenWebUI-Weboberfläche, und das Modell sieht das Bild.
- Ob das gewählte Modell Bilder versteht, steht in den Modell-Infos (`info.meta.capabilities.vision`). Ohne
  diese Fähigkeit bietet das Gerät an, für diese Frage auf ein Modell mit Bildverständnis zu wechseln.
- Die Vorschau am Gerät nutzt die vorhandene Bild-Pipeline (`image_pipeline`: Graustufen, Dithering).

**Risiken:**
- Datenschutz: Das Foto liegt in OpenWebUI. Darauf weist das Gerät beim ersten Mal hin.
- Größe über 4G: Der Hub verkleinert das Bild, und das Gerät lädt nur die Vorschau.

---

## 4. Bluetooth-Tastatur

**Wozu.** Längere Texte bequem tippen, z. B. mit einer kleinen Reisetastatur, wenn das Gerät im Dock steht.

**Bedienung.**
- Einstellungen → „Bluetooth-Tastatur“ → „Koppeln“. Das Gerät sucht 30 Sekunden lang und zeigt gefundene
  Tastaturen. Antippen koppelt; falls nötig, zeigt das Gerät einen Code zum Abtippen.
- Danach verbindet sich die Tastatur von selbst, sobald sie eingeschaltet wird. In der Statusleiste erscheint
  ein kleines Tastatursymbol.
- Jede Taste öffnet die Bildschirmtastatur bzw. tippt in das offene Feld, Enter sendet. Strg+Enter macht einen
  Zeilenumbruch, Esc entspricht HOME, Bild↑/Bild↓ blättern. Strg+F öffnet in der Chat-Liste die Suche.
- Ist eine Tastatur verbunden, blendet sich die Bildschirmtastatur aus, und das Textfeld wird größer. Die
  Wortvorschläge bleiben.

**Technik.**
- Der BLE-Central-Stack (NimBLE) ist im Board vorhanden. Gebraucht wird der HID-Host (`esp_hidh`) mit
  „Report Protocol“. Die Tastatur-Reports (Modifikator + 6 Tasten) werden mit einer Tabelle für deutsches
  bzw. englisches Layout in UTF-8 übersetzt.
- In der UI-Schicht ist alles vorhanden: `Ui::KeyboardInput/KeyboardBackspace/KeyboardSubmit` nimmt heute
  schon die PC-Tastatur im virtuellen Gerät an. Die Bluetooth-Tastatur ruft dieselben Funktionen auf.
- Die Kopplungsdaten liegen im NVS (verschlüsselt, wie der API-Schlüssel).
- Energie: Der Scan läuft nur auf Wunsch. Verbunden wird mit langem Verbindungsintervall, im Akkubetrieb
  trennt das Gerät nach der Standby-Zeit.

**Risiken:**
- BT-Audio-Chip und BLE teilen sich die Antenne bzw. Funkzeit; das muss auf der Hardware getestet werden.
- Manche Tastaturen können nur „Classic“-Bluetooth statt BLE; das unterstützt der ESP32-S31 nicht. Die
  Bedienungsanleitung muss das klar sagen.

---

## 5. Aktivierungswort

**Wozu.** Im Dock freihändig fragen: „Hey Ink, wie wird das Wetter?“, ohne eine Taste zu drücken.

**Bedienung.**
- Nur im Dock und nur, wenn in den Einstellungen bewusst eingeschaltet (Vorgabe: aus). Im Akkubetrieb ist es
  immer aus.
- Ein sichtbares Mikrofon-Symbol in der Statusleiste zeigt, dass das Gerät auf das Wort wartet. HOME halten
  schaltet es sofort stumm.
- Nach dem Wort hört das Gerät zu wie bei gedrückter Sprechtaste und schließt die Aufnahme selbst nach
  1,2 Sekunden Stille (Sprachende-Erkennung).

**Technik.**
- Die Erkennung läuft auf dem Gerät mit ESP-SR (WakeNet). Es wird nichts gesendet, bevor das Wort erkannt
  ist. Das ist der Kern des Datenschutzversprechens.
- Ein fertiges Modell („Hi ESP“, „Alexa“ u. a.) ist sofort nutzbar. Ein eigenes „Hey Ink“ braucht ein
  trainiertes Modell (Espressif-Dienst oder eigenes Training); das ist ein eigenes Projekt.
- Audio: Der BT-Audio-Chip muss dauerhaft 16-kHz-Mono liefern, solange das Wort aktiv ist. Der Puffer liegt im
  PSRAM; WakeNet braucht laut Espressif etwa 20 % einer Kern-Zeit.
- Sprachende-Erkennung: ESP-SR VAD oder eine einfache Energie-Schwelle. Danach geht es in den bestehenden
  Ablauf (`AppController::PttDown/PttUp`), nur eben ohne Taste.
- Im virtuellen Gerät lässt sich der Ablauf testen, wenn ein „Wort erkannt“-Knopf das Ereignis auslöst. Die
  Erkennung selbst lässt sich nur auf der Hardware prüfen.

**Risiken:**
- Ob die ESP-SR-Bibliotheken für den ESP32-S31 schon vorliegen, ist offen und muss vor dem Start geprüft
  werden. Ohne sie fällt die Idee auf Phase 5+ zurück.
- Fehlauslösungen im Wohnzimmer: Der Schwellwert muss einstellbar sein, und ein Ton bestätigt jede Auslösung.
- Stromverbrauch im Dock unkritisch, im Akkubetrieb bewusst ausgeschlossen.

---

## 6. E-Book-Reader

**Wozu.** Das Gerät ist ein E-Ink-Lesegerät – Bücher lesen liegt nahe, und der Lesemodus war schon da.

**Umsetzung (0.12.0).**
- **Umwandlung im Hub statt auf dem Gerät:** `hub/app/epub.py` liest das EPUB (`container.xml` → OPF mit Metadaten,
  Manifest, Spine → XHTML je Kapitel, Titel aus EPUB-3-`nav` bzw. EPUB-2-NCX) und erzeugt einfaches Markdown
  (Überschriften, Absätze, Listen, Hervorhebungen, Zitate). Nur Standardbibliothek; Schutz vor Zip-Bomben
  (Größen-/Eintragsgrenzen) und XML-Entitäten. Lange Kapitel werden bei 60 000 Zeichen geteilt.
- **Hub-API:** `GET/POST /api/books`, `GET /api/books/{id}/chapter/{n}` (text/markdown), `DELETE /api/books/{id}`;
  Ablage unter `/data/books/<id>/`.
- **Gerät:** Bildschirm „Bücher“ (Liste, Lesestand, Inhaltsverzeichnis), Kapitel im Lesemodus mit Kapitelwechsel am
  Seitenende, Lesestand `book:<id>` = Kapitel:Seite. Vorlesen und Schriftgröße wie im Lesemodus.

**Warum im Hub:** Der Hub läuft ohnehin, die Umwandlung ist dort einfach testbar, und das Gerät braucht weder ZIP noch
XML-Parser noch Platz für ganze Bücher – es lädt nur das aktuelle Kapitel (typisch 10–60 KB).

**Vorlagen und Ideen aus anderen Projekten** (gesichtet, kein Code übernommen):

| Projekt | Was es zeigt | Lizenz |
|---|---|---|
| [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader) | vollständige E-Reader-Firmware für ESP32 (C3/S3), **unterstützt den Metalio E-Ink 4** (Vorgänger mit ESP32-S3) über das freeink-SDK; EPUB 2/3 mit expat + miniz, Silbentrennung, KOReader-Sync, OPDS, Calibre-Funk, Datei-Upload per Web | MIT |
| [Fork von mr-tbot](https://github.com/mr-tbot/crosspoint-reader) | Variante desselben Readers | MIT |
| [atomic14 diy-esp32-epub-reader](https://github.com/atomic14/diy-esp32-epub-reader) / [Hackaday-Projekt](https://hackaday.io/project/181938-diy-epub-reader) | EPUB direkt auf dem ESP32: miniz + TinyXML2, Seitenlayout im PSRAM, Cache auf SD | siehe Repo |
| [martinberlin epdiy-esp32-epub-reader](https://github.com/martinberlin/epdiy-esp32-epub-reader) | derselbe Ansatz auf epdiy-Displays (wie unseres) | siehe Repo |
| [rolling_epub (ESP-IDF-Komponente)](https://components.espressif.com/components/mokummk/rolling_epub/versions/1.0.0/readme) | EPUB-Parser in C als fertige ESP-IDF-Komponente | siehe Komponente |
| [papyrix-reader](https://github.com/maelremrem/papyrix-reader) | weiterer ESP32-E-Reader | siehe Repo |
| [M5PaperEpubReader](https://github.com/raphaelfukuda/M5PaperEpubReader) | EPUB auf M5Paper (ESP32 + E-Ink) | siehe Repo |
| [LilyBook](https://github.com/Dejvino/lilybook) | E-Book-Reader für LilyGO-E-Paper | siehe Repo |
| [FlickBook für Inkplate 6](https://www.hackster.io/news/spiros-bond-s-flickbook-firmware-turns-soldered-electronics-s-inkplate-6-flick-into-a-diy-ereader-38aa50f7ed0c) | E-Reader-Firmware auf ESP32 + E-Ink | siehe Artikel |
| [smol-epub](https://github.com/hansmrtn/smol-epub), [epub-stream](https://docs.rs/epub-stream) | speicherarme EPUB-Leser in Rust (Streaming statt ganz entpacken) | siehe Repo |
| [LWN: E-Reader-Firmware](https://lwn.net/Articles/1087635/) | Überblick über freie E-Reader-Firmware | – |
| [Metalio E-Ink4 Plus (CircuitDigest)](https://circuitdigest.com/news/metalio-e-ink4-plus-is-an-open-source-e-reader-built-on-the-new-esp32-s31) | unser Gerät ist ausdrücklich als offener E-Reader gedacht | – |

**Nächste Schritte (später):**
- **Ohne Hub lesen:** EPUBs auf der SD-Karte direkt am Gerät öffnen. Vorlage dafür ist der EPUB-Teil von CrossPoint
  (MIT, `lib/Epub`, expat + miniz) – passt lizenzrechtlich zu uns. Alternativ `rolling_epub` als IDF-Komponente.
- **Hardware-Phase:** CrossPoint und das freeink-SDK enthalten Treiber und Pinbelegung für den Metalio E-Ink 4; für den
  E-Ink4 Plus (ESP32-S31) vor Phase 2 vergleichen, was sich übernehmen lässt (Display, Tasten, PMIC/Abschalten, Akku).
- KOReader-Lesestand-Sync, OPDS-Kataloge (z. B. Calibre-Server), Wörterbuch-Nachschlagen per Assistent („Was heißt …?“
  direkt aus dem Buch), Bilder in Kapiteln.

---

## Was schon vorbereitet ist

- **Bluetooth-Tastatur (0.13.0):** `HidKeyboard` übersetzt HID-Berichte (DE/US, Medientasten), `Ui::OnHid` bedient
  damit alle Bildschirme. Es fehlt nur der BLE-HID-Host.
- **Freihand (0.13.0):** `AppController::HandsFree` nimmt bis zur Sprechpause auf; das Aktivierungswort muss sie nur
  noch auslösen.
- **Eingabe:** Die UI-Funktionen für Text von außen (`KeyboardInput`, `KeyboardSubmit`) gibt es (Bluetooth-Tastatur).
- **Sprache ohne Taste:** `PttDown/PttUp` sind von der Taste getrennt (Aktivierungswort).
- **Hub ↔ Gerät:** `hub_sync` bietet einen Abgleich mit Revisionsnummer, den Foto-Upload und Notiz-Warteschlange
  mitbenutzen können.
- **Listen aus OpenWebUI:** Laden, Suchen und Anpinnen gibt es schon (Chat-Verlauf, Vorlage für die Notizen).
- **Bilder:** Graustufen und Dithering für die Vorschau gibt es schon (`image_pipeline`).
- **Seiten:** `markdown_blocks` und `Pager` paginieren bereits (Lesemodus).
