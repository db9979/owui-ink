# Bedienung

## Hardwaretasten

| Taste | Kurz drücken | Halten |
|---|---|---|
| **BOOT** | – | sprechen, loslassen sendet (unterbricht eine laufende Antwort) |
| BOOT im Meeting | Pause / Weiter | – |
| **HOME** | zurück, laufende Antwort stoppen, Hinweis schließen; im Chat: zum Start; am Start zweimal: letzten Chat öffnen | Schnelleinstellungen (0,7 s) |
| **‹ / ›** | blättern, sofort beim Drücken | zum Anfang bzw. Ende (0,7 s) |
| **+ / −** | Lautstärke in 10er-Schritten (kurze Einblendung) | Licht heller bzw. dunkler, wiederholt alle 0,4 s |
| **POWER** | Standby bzw. aufwecken | Ausschalten-Menü (2 s): Ausschalten, Neu starten, Abbrechen |

- Im Standby weckt **jede Taste** und jede Berührung das Gerät; dieser Druck löst sonst nichts aus.
- Blättern reagiert beim Drücken (wie bei einem Lesegerät). Die anderen Tasten wirken beim Loslassen, weil Halten
  bei ihnen eine zweite Belegung hat.
- Das Gerät zeigt die Belegung auch selbst an: *Einstellungen → Tastenbelegung*.

Touch: Uhrzeit oder Akku in der Statusleiste antippen öffnet die Schnelleinstellungen, das Lautsprecher-Symbol schaltet
das Vorlesen um, der Assistentenname öffnet die Assistentenwahl, die Netzanzeige die Netzwerk-Seite.

Im virtuellen Gerät des Hubs: Leertaste = BOOT, Esc = HOME, Pfeil-/Bildtasten = ‹ ›, `+`/`−` = Lautstärke,
`P` = POWER. Halten wirkt wie am Gerät.

## Tastatur und Wortvorschläge

Direkt auf der Bildschirmtastatur sitzt eine Vorschlagsleiste:

- **Leeres Feld:** die Antwortvorschläge des Assistenten. Antippen übernimmt den ganzen Satz.
- **Beim Tippen:** bis zu drei Wörter, die zum angefangenen Wort passen. Der erste Vorschlag ist fett. Antippen ersetzt das
  Wort und setzt ein Leerzeichen dahinter.
- Umlaute dürfen ohne Punkte getippt werden: „fur“ schlägt „für“ vor. Am Satzanfang kommen die Vorschläge großgeschrieben.
- Das Gerät lernt die Wörter, die du selbst benutzt (getippt oder gesprochen, bis zu 300 Wörter); sie stehen vor der
  eingebauten Liste. Gespeichert wird nur auf dem Gerät.
- **Nächstes Wort:** Direkt nach einem Leerzeichen schlägt die Leiste das wahrscheinlich nächste Wort vor, z. B. nach
  „Wie wird das“ gleich „Wetter“. Zuerst kommen Wortfolgen, die du selbst schon benutzt hast (bis zu 400), dann
  eingebaute Folgen, dann deine häufigsten eigenen Wörter. Nach einem Punkt, Komma, Frage- oder Ausrufezeichen beginnt
  die Vorhersage neu.
- **Tippfehler:** Passt kein Wortanfang, schlägt die Leiste ähnliche Wörter vor („Wetetr“ → „Wetter“, „brauceh“ →
  „brauche“): ab drei Buchstaben ein vertauschter, fehlender oder falscher Buchstabe, ab sechs Buchstaben zwei.
- **Eigene Wörter verwalten:** im Hub unter *Eigene Wörter* (siehe unten).

### Diktieren

Auf der Tastatur schreibt Sprache ins Textfeld, statt gleich zu senden: **Diktieren** oben in der Mitte halten (oder BOOT
halten), sprechen, loslassen. Der erkannte Text wird angehängt, die Leiste zeigt währenddessen „Hört zu …“. Danach
korrigieren und mit *Senden* abschicken.

## Chats (Verlauf)

*Chats* unten rechts öffnet den Verlauf aus OpenWebUI, neueste zuerst.

- **Angepinnt:** Angepinnte Chats stehen oben in einem eigenen Abschnitt, wie in der Weboberfläche.
- **„…“** rechts neben einem Chat klappt die Aktionen auf: *Anpinnen* bzw. *Lösen* und *Löschen*. Gelöscht wird erst
  beim zweiten Tipp („Wirklich löschen“); der Chat ist dann auch in OpenWebUI gelöscht. Ist er gerade offen, beginnt ein
  neuer Chat.
- **Suchen** öffnet die Tastatur; gesucht wird in Titeln und Inhalten (über OpenWebUI). *Alle Chats* führt zurück zur
  ganzen Liste.
- **Am PC weitergeführt:** Läuft ein geöffneter Chat parallel in der Weboberfläche weiter, holt das Gerät den neuen
  Stand still nach. Vorgelesen wird dabei nichts, und das Gerät fragt nicht im Hintergrund nach (das spart Akku).
  Nachgeladen wird:
  - beim Zurückkehren in den Chat, etwa aus der Chat-Liste, dem Reader oder dem Standby
  - mit dem Knopf **Aktualisieren** links in der Leiste über den Bedienknöpfen

  Schreibt OpenWebUI die Antwort noch, steht daneben „Läuft noch im Web …“. Dann später noch einmal tippen. Eine eigene
  Frage hängt danach an die neueste Antwort an.
- **Zweige:** Wurde eine Antwort in der Weboberfläche neu erzeugt oder eine Frage bearbeitet, steht unter der Nachricht
  „‹ Antwort 2 / 3 ›“ bzw. „‹ Frage 1 / 2 ›“. Die Pfeile schalten wie im Web zwischen den Fassungen um; der Rest des Chats
  folgt dem gewählten Zweig.
- **Fotos in Fragen:** Eine Frage mit Foto zeigt beim erneuten Öffnen das Bild, nicht mehr den Bildcode.
- **Ohne Netz gefragt:** Eine getippte Frage wartet im Chat („Wartet auf Netz …“) und geht von selbst ab, sobald das Netz
  wieder da ist. Es können bis zu fünf Fragen warten; sie gehen der Reihe nach ab, jeweils wenn die vorige Antwort
  fertig ist. Bei mehr als fünf fällt die älteste weg. *Neuer Chat* verwirft die wartenden Fragen.
- **Vorlesen:** Unter jeder fertigen Antwort steht **Vorlesen**, auch in wieder geöffneten Chats. Noch einmal tippen
  hält an. Lange Antworten haben daneben **Lesen ›** für den Lesemodus.
- **Lange Chats:** Das Gerät baut nur die letzten 40 Nachrichten auf. Darüber steht **Ältere Nachrichten zeigen (n)**;
  das lädt jeweils 40 weitere und zeigt die Seite direkt vor der Stelle, an der du warst. So bleiben auch sehr lange
  Chats schnell und sparsam im Speicher.

## Live-Status während der Antwort

Solange der Assistent arbeitet, zeigt die Leiste über der Antwort, was gerade passiert, z. B. „Suche „Wetter Freiburg““
oder „5 Seiten durchsucht“. Die Meldungen kommen von OpenWebUI (Websuche, Wissen, eigene Werkzeuge); bekannte englische
Meldungen übersetzt das Gerät.

## Quellen einer Antwort

Unter einer Antwort mit Websuche oder Wissen steht die Kurzliste *Quellen* (bis zu fünf Einträge, rechts „Alle N ›“).
Antippen öffnet **Quellen der Antwort**: alle Quellen mit Nummer, Titel, Website und vollständiger Adresse. Die Nummern
entsprechen den Verweisen [1], [2] … im Antworttext. Blättern mit ‹ › (Tasten, Knöpfe unten oder Wischen),
**HOME** oder *Schließen* führt an dieselbe Stelle im Gespräch zurück.

## Einstellungen am Gerät

**Schnelleinstellungen** (HOME halten oder Uhrzeit antippen): Beleuchtung, Lautstärke, Vorlesen, Websuche und der Weg zu
allen Einstellungen.

**Einstellungen**, blätterbar mit ‹ ›:

| Bereich | Einstellung | Vorgabe |
|---|---|---|
| Anzeige & Licht | Beleuchtung 0–100 % (0 = aus) | 30 % |
| | Lichtfarbe kalt ↔ warm | 40 % |
| | Licht aus nach (nur Akku): nie, 15 s, 30 s, 1 Min., 5 Min. | 30 s |
| | Licht im Dock an | an |
| | Schriftgröße: Klein, Normal, Groß (Lesetext; Bedienelemente bleiben gleich) | Normal |
| Ton & Sprache | Lautstärke | 60 % |
| | Antworten vorlesen | an |
| | Sprache: Deutsch, English (Oberfläche, Spracherkennung und Antworten) | Deutsch |
| | Audio testen: Zustand des Audio-Chips, Ton abspielen, Mikrofon testen (3 s Aufnahme mit Pegel, danach Wiedergabe) | – |
| Assistent | Assistent wählen, Websuche | – |
| Verbindung | Netzwerk, Datensparmodus (Automatisch = nur auf 4G, An, Aus) | Automatisch |
| Gerät | Standby nach (nur Akku): nie, 2, 5, 15, 30 Min. | 5 Min. |
| | Stromsparen im Standby: Normal, Stark (Test: das Gerät schläft im Standby tiefer, nur im Akkubetrieb) | Normal |
| | Tastenbelegung, Rahmentasten messen, Einrichtung (QR-Code), Version, Neu starten, Ausschalten | – |

Beleuchtung und Lichtfarbe wirken am Gerät direkt auf das Vorderlicht (kalt- und warmweiße LEDs, höchstens 20 %
Leistung wie beim Hersteller).

Am USB-Kabel oder im Dock gilt das Gerät als angedockt: kein Standby, das Licht folgt *Licht im Dock*. Die
Geräteseite im Hub zeigt Akkustrom und -spannung, den Verbrauch je Zustand (in Bedienung, Licht aus, Standby) und
die geschätzte Restlaufzeit.

**Rahmentasten messen** zeigt die Koordinaten, die der Touch-Controller beim Drücken von HOME, ‹ und › am Rahmen meldet.
Die letzten zehn Werte stehen auch auf der Geräteseite im Hub; sie werden für die spätere Tastenbelegung gebraucht.

Licht und Standby: Jede Bedienung schaltet das Licht wieder ein und startet die Standby-Zeit neu. Während eine Antwort
läuft oder ein Meeting aufnimmt, gehen weder Licht noch Gerät aus. Angedockt (USB-Strom) gibt es keinen Standby.

## Lesemodus

Unter langen Antworten (ab etwa zwei Bildschirmseiten) steht **Lesen ›**. Der Lesemodus zeigt nur den Text, oben Titel
und Seite.

- Blättern: ‹ › bzw. NEXT/PREV, Wischen, oder den **rechten bzw. linken Rand** antippen. Halten springt an Anfang/Ende.
- **Mitte antippen** zeigt die Leiste: **A− / A+** (Schriftgröße, gilt fürs ganze Gerät), **Vorlesen ab hier** (liest ab
  dem ersten Absatz dieser Seite), **Schließen**.
- HOME stoppt zuerst das Vorlesen, ein zweites HOME schließt den Lesemodus. Man landet an derselben Stelle im Gespräch.
- Lesezeichen: Das Gerät merkt sich je Antwort die Seite („Weiter auf Seite 7“); die letzten 50 bleiben gespeichert.

## Notizen

Notizen liegen in **OpenWebUI** (Bereich „Notizen“ der Weboberfläche) und sind am PC wie am Gerät dieselben.

- Kachel **Notizen** im leeren Gespräch: Liste mit angepinnten Notizen zuerst, **Suchen**, **+ Neue Notiz**.
- Antippen öffnet die Notiz im Lesemodus; die Leiste hat dort zusätzlich **Bearbeiten** und **Mit Assistent besprechen**
  (neuer Chat mit der Notiz als Frage).
- **…** je Notiz: Bearbeiten, Anpinnen/Lösen, Löschen (zweimal tippen), Mit Assistent besprechen.
- **Schnell per Sprache:** Einen Satz mit **„Notiz: …“** (englisch „Note: …“) beginnen. Er wird gespeichert, nicht
  gefragt; das Gerät bestätigt mit „Notiz gespeichert“. Getippt funktioniert das genauso.
- **Ohne Netz** wartet die Notiz im Gerät („1 wartet auf Übertragung“) und wird beim nächsten Verbinden übertragen.
- Fehlt die Funktion in OpenWebUI (Admin → Einstellungen → Funktionen bzw. Recht „Notizen“), zeigt das Gerät einen
  Hinweis.

## Bücher (EPUB und PDF)

1. Im Hub unter **Inhalte → Bücher** EPUB- oder PDF-Dateien hochladen (ohne Kopierschutz, bis 500 MB). Der Hub wandelt
   sie in Kapitel aus einfachem Text um.
   - **PDF:** Kapitel kommen aus den Lesezeichen der PDF, sonst aus großen Überschriften, sonst je bis zu 12 Seiten
     („Seiten 1–12“). Passwortgeschützte PDFs lassen sich nicht lesen.
   - **Darstellung je PDF** (Auswahl neben dem Buch im Hub, wirkt am Gerät beim nächsten Öffnen):
     - **Text mit Bildern** (Standard): fließender Text in Geräteschrift. Mehrspaltige Seiten werden Spalte für Spalte
       gelesen. Kopf- und Fußzeilen samt Seitenzahlen fallen weg. Absätze laufen über Seitengrenzen weiter.
       Abbildungen (Fotos und Diagramme) stehen an ihrer Stelle im Text; antippen öffnet sie groß.
     - **Ganze Seiten:** jede Seite als Bild, weiße Ränder abgeschnitten. Gut für Zeitschriften, Formeln und Tabellen,
       also alles, wo das Layout zählt. Antippen rechts/links blättert.
     - **Seiten quer (größer):** jede Seite als obere und untere Hälfte, gedreht. Das Gerät **nach links drehen**
       (gegen den Uhrzeigersinn). Die Schrift ist dann etwa 1,8× so groß, gut für A4.
   - **Gescannte PDFs** (ohne Textebene) gehen nur als Seiten; Texterkennung gibt es nicht.
   - PDFs, die vor Version 0.19 hochgeladen wurden, kennen nur den Text. Für Bilder und Seiten **einmal neu hochladen**;
     Lesestand und Ordner bleiben.
2. **Ordner:** Mit **Neuer Ordner** anlegen (mit „/“ verschachteln, z. B. „Romane/Krimis“, bis 4 Ebenen). Bücher per
   **Verschieben** oder durch Ziehen auf einen Ordner einsortieren; Hochladen landet im gerade geöffneten Ordner.
   **Umbenennen** nimmt Bücher und Unterordner mit, **Auflösen** schiebt den Inhalt eine Ebene nach oben (gelöscht wird
   dabei nichts).
3. Am Gerät die Kachel **Bücher** öffnen (erscheint, sobald ein Hub eingerichtet ist). Oben stehen die Ordner, darunter
   die Bücher dieser Ebene; **Schließen** geht im Ordner eine Ebene zurück. Antippen öffnet das Buch am letzten
   Lesestand, **Inhalt** zeigt die Kapitel.
3. Gelesen wird im Lesemodus: Am Kapitelende geht es mit ›/NEXT ins nächste Kapitel, am Anfang mit ‹ zurück. Schrift,
   Vorlesen und **Inhalt** gibt es über die Leiste (Mitte antippen). Der Lesestand (Kapitel und Seite) bleibt je Buch
   am Gerät gespeichert.
4. **Merken:** merkt sich die aktuelle Seite. Das Gerät nimmt den ersten richtigen Absatz der Seite als Auszug und legt
   zusätzlich eine **Notiz** in OpenWebUI an (Zitat, Buch, Kapitel und Seite). Die Markierungen stehen unter **Inhalt**
   im Abschnitt *Markierungen* (bis zu 30 je Buch, neueste oben); antippen springt an die Stelle.
5. **Fragen:** eine Frage zu dieser Seite. Die Tastatur öffnet sich; die Frage geht als neuer Chat ab, zusammen mit dem
   Text der Seite, dem Buchtitel und dem Kapitel. *Abbrechen* führt zurück ins Buch.

6. **Vorlesen (Hörbuch):** In der Leiste startet **Vorlesen** das Buch ab der aktuellen Seite. Das Gerät liest
   Kapitel für Kapitel weiter, blättert mit und merkt sich die Stelle; beim nächsten Mal geht es dort weiter. Oben steht
   „Liest vor“ und mit Timer die Restzeit („noch 23 min“). **Timer** wechselt zwischen aus, 15, 30 und 60 Minuten und
   *Kapitelende*. Ist die Zeit um, endet das Vorlesen nach dem laufenden Satz. Die Sprachausgabe kommt aus OpenWebUI,
   darum braucht Vorlesen Netz; ohne Netz kommt ein Hinweis.
7. **Wörterbuch:** Lange auf ein Wort drücken. Unten erscheint eine kurze Erklärung (Bedeutung im Satz, Grundform, bei
   fremder Sprache die Übersetzung), gefragt beim gerade gewählten Modell, ohne dass ein Chat entsteht. **Als Vokabel
   merken** hängt Wort und Erklärung an die OpenWebUI-Notiz **Vokabeln** an (ohne Netz wartet der Eintrag wie andere
   Notizen). Geht in Textbüchern und im Lesemodus, nicht in der Seitenansicht von PDFs.

Bei EPUBs werden Bilder, Tabellen und Fußnoten nicht dargestellt (Bildbeschreibungen erscheinen als Text). Die Umwandlung steht in
`hub/app/epub.py` und `hub/app/pdf.py`.

## Erinnerungen

- **Am Gerät:** „Erinnere mich um 17 Uhr an den Anruf“, „… um 17:30 …“, „… in 20 Minuten …“, „… in 2 Stunden …“,
  „… morgen um 8 …“ – getippt oder gesprochen. Auf Englisch: „remind me at 5 pm / in 20 minutes / tomorrow at 8 …“. Das
  Gerät legt die Erinnerung selbst an, ohne Modell und auch ohne Netz, und bestätigt mit der Uhrzeit.
- **Fällig:** Das Gerät vibriert dreimal und zeigt eine Karte mit **Erledigt** und **In 10 Min.** Im Standby vibriert
  es nur; die Karte erscheint nach dem Aufwachen.
- Der Startbildschirm zeigt die nächste Erinnerung; antippen öffnet die Liste **Erinnerungen** (löschen per Antippen).
- **Im Hub:** Karte **Erinnerungen** auf der Geräteseite: Datum, Uhrzeit und Text eingeben, Liste, löschen. So geht es
  auch vom Handy. Gerät und Hub gleichen sich alle 5 Minuten und nach jeder Änderung ab.
- **Uhrzeit:** kommt aus dem Netz (SNTP). Die Zeitzone stellst du im Hub unter **Assistent → Zeitzone** ein
  (Standard: Mitteleuropa mit Sommerzeit). Solange die Uhr nicht gestellt ist, zeigt die Statuszeile keine Uhrzeit.

## Ohne Netz

Das Gerät hält einen Offline-Speicher (auf dem Gerät 5,5 MB Flash, im virtuellen Gerät nur bis zum Neuladen der Seite).
Er ist ein Zwischenspeicher: Ist er voll, fliegt das am längsten nicht Benutzte heraus.

| Was | Wann gespeichert | Ohne Netz |
|---|---|---|
| **Bücher** | jedes gelesene Kapitel; im WLAN (ohne Datensparmodus) die nächsten zwei im Voraus; im Inhaltsverzeichnis **Für offline laden** holt das ganze Buch mit Fortschritt | Bücherliste zeigt „offline“ bzw. „2/9 offline“; gespeicherte Kapitel öffnen sofort, auch mit Netz. Platz für Bücher: etwa 3 MB Text |
| **Chats** | Chat-Liste (erste Seite, angepinnte) und jeder geöffnete Chat bis 400 KB, höchstens 12 | Liste und Chat mit „Offline – Stand von 14:05“; eine Frage darin wartet in der Warteschlange |
| **Mitteilungen** | der letzte Abruf | nach einem Neustart sofort da; Gelesen und Antworten gehen raus, sobald das Netz da ist |
| **Fragen** | Warteschlange (bis 5) samt Chat | übersteht Neustart und Ausschalten; nach dem Start öffnet das Gerät den Chat und sendet dort |
| **Notizen** | offline geschriebene | wie bisher, werden nachgereicht |

Bilder in Antworten und Seitenbilder von PDF-Büchern („Seiten“, „quer“) brauchen weiter das Netz.

## Fragen zu Fotos

Das Gerät hat keine Kamera; das Foto kommt vom Handy.

1. Am Handy die Hub-Seite **Foto** öffnen (Startseite → *Foto-Seite öffnen*, Adresse `…/photo.html`).
2. **Foto machen** oder **Aus der Galerie**. Der Hub verkleinert es (1024 px, ohne Ortsdaten) und hält es 30 Minuten
   bereit.
3. Am Gerät erscheint das Foto als Vorschau (im leeren Gespräch und über dem Textfeld, sonst kurzer Hinweis). Jetzt die
   Frage sprechen oder tippen – ohne Text gilt „Was ist auf dem Foto?“. Die Frage geht mit dem Bild an das Modell, das
   Foto steht danach klein über der Frage. **Foto entfernen** verwirft es.

Das gewählte Modell muss Bilder verstehen (in OpenWebUI: Modell → Fähigkeiten → *Vision*); sonst meldet das Gerät das.

## Startbildschirm

Im leeren Gespräch zeigt der Start, was als Nächstes ansteht. Leere Teile entfallen.
- **Kopf:** das kurze Datum („Di, 15. Dez“). Rechts stehen schwarze Marken für das, was auf dich wartet, z. B. „2 neu“
  (Mitteilungen) oder „1 bereit“ (Werkstatt). Antippen öffnet die jeweilige Liste.
- **Für dich:** Gibt es ungelesene Mitteilungen, steht die neueste als dunkle Karte darunter: Art, Absender, Zeit,
  Titel und die ersten Zeilen. Antippen öffnet sie.
- **Weiter:** Diese Karte hat bis zu drei Zeilen:
  - **Weiter:** der zuletzt geänderte Chat aus OpenWebUI. Ging er seit dem letzten Blick am Gerät im Web weiter, steht
    „im Web weitergeführt“ darunter.
  - **Weiterlesen:** das zuletzt gelesene Buch, mit Kapitel und Fortschritt
  - **Werkstatt:** der erste Auftrag, der bereit oder geplant ist

  Ein Tipp setzt fort.
- **Schnellstart:** die Fragen aus dem Hub als Marken in zwei gleich breiten Spalten. „…“ heißt: erst bearbeiten.
- **Funktionen:** Mitteilungen (mit Zähler), Meeting, Chats, Notizen, Bücher und Werkstatt, jeweils mit Symbol.
- **Letzte Chats:** die nächsten drei Chats mit Datum, darunter **Suchen …** (öffnet die Tastatur, sucht in Titeln und
  Inhalten) und *Alle Chats →*. Steht oben eine Mitteilung oder ein Foto, ist es einer weniger.

Welche Kacheln und wie viele letzte Chats erscheinen, stellt der Hub ein (siehe „Einstellungen und eigene Wörter im
Hub“). Ist noch nichts da (kein Chat, kein Buch), steht ein kurzer Hinweis, wie man anfängt.
**HOME** aus einem Chat führt hierher; HOME zweimal schnell öffnet den letzten Chat wieder.

Die Chat-Liste lädt der Start still, ohne Fehlermeldung, wenn OpenWebUI nicht erreichbar ist. Er lädt sie höchstens
einmal pro Minute und nur, während der Start zu sehen ist.

## Mitteilungen

Was OpenWebUI von sich aus erzeugt, erscheint auch am Gerät:
- **Automationen**, z. B. ein tägliches Morgen-Briefing. Der Text ist die Antwort des Laufs.
- **Kanäle:** Nachrichten anderer Nutzer in den Kanälen, die du im Hub auswählst. Eigene Nachrichten erscheinen nicht.
- **Posteingang:** Erwähnungen, Antworten, Erinnerungen, Ankündigungen und fehlgeschlagene Automationen.

Der Hub fragt OpenWebUI jede Minute ab und sammelt alles (höchstens 100 Einträge, 14 Tage). Das Gerät fragt nur den Hub: wach jede Minute, im Standby nach Einstellung.

**Am Gerät**
- **Neues im Wachbetrieb:** Unten erscheint kurz „Neu: …“. Antippen öffnet die Mitteilung. Der Hinweis kommt nicht während Aufnahme, Antwort oder Tippen und nicht in der Ruhezeit.
- **Liste:** Kachel **Mitteilungen** auf dem Startbildschirm. Ungelesene stehen fett mit Punkt. **Alle gelesen** setzt alle auf gelesen.
- **Lesen:** Antippen öffnet die Mitteilung im Lesemodus (blättern, Schrift, Vorlesen). Sie gilt damit als gelesen, auch in OpenWebUI.
- **Weiter:** Die Leiste (Mitte antippen) hat je nach Art einen Knopf:
  - Automation: **Im Chat weiter** öffnet den Chat des Laufs. Dort wie gewohnt weiterfragen.
  - Kanal: **Antworten** öffnet die Tastatur. Die Antwort geht als Antwort im Thread in den Kanal. Die Sprechtaste diktiert direkt eine Antwort.
- **Standby:** Unter der Uhr stehen die bis zu drei neuesten ungelesenen Mitteilungen mit den ersten Zeilen. Kommt im Standby etwas Neues, wird das Standby-Bild einmal neu gezeichnet. Antippen der Einträge weckt das Gerät und zeigt die Liste.
  Ohne Mitteilungen stehen dort „Du liest: … · Kapitel x / y“ und „Zuletzt: <Chat>“; Antippen weckt und setzt fort.
- **Einstellungen → Gerät:**
  - **Mitteilungen zeigen** (an/aus)
  - **Im Standby nach Mitteilungen sehen:** 5, 15, 30 oder 60 Minuten oder nie. Beides geht auch im Hub unter Gerät → Energie.

**Im Hub (Inhalte → Mitteilungen):** Mit Konten (siehe [konten.md](konten.md)) hat jede Person ihre eigenen
Mitteilungen und Einstellungen.
- Quellen an/aus
- Kanäle zum Ankreuzen. Neu gewählte Kanäle zählen ab jetzt, ohne alte Nachrichten.
- Ruhezeit von/bis (dann kein Hinweis am Gerät, die Liste füllt sich trotzdem)
- **Jetzt abrufen**
- die letzten Einträge zur Kontrolle

**In OpenWebUI muss eingeschaltet sein:**
- Für Automationen: die Automationen selbst. Sie laufen im Konto des API-Schlüssels (mit Konten: im eigenen Konto).
- Für Kanäle: *Admin → Einstellungen → Allgemein → Kanäle*. Der Schlüssel muss Mitglied der Kanäle sein.
- Für den Posteingang: *Admin → Einstellungen → Benachrichtigungen*. Ist das aus, überspringt der Hub den Posteingang still.

Der Hub nimmt den Schlüssel, den das Gerät mitschickt, sonst `DEVICE_API_KEY` bzw. `OWUI_API_KEY`. Mit `OWUI_INK_INBOX=0` ist das Abrufen aus, und `OWUI_INK_INBOX_POLL_S` setzt den Takt in Sekunden (mindestens 15).

## Einstellungen und eigene Wörter im Hub

Auf der Startseite des Hubs gibt es zwei Karten für das Gerät:

- **Gerät einstellen:** Licht, Lichtfarbe, Lautstärke, Schrift, *Licht aus* und *Standby* (Akku) sowie *Licht im Dock*.
  *An das Gerät senden* speichert die Werte; das Gerät übernimmt sie beim nächsten Abgleich (virtuelles Gerät: sofort
  beim Öffnen und alle 15 Sekunden). Was du danach am Gerät selbst einstellst, gilt weiter, bis im Hub wieder etwas
  gesendet wird. Die Karte zeigt, wann sich das Gerät zuletzt gemeldet hat und mit welcher Firmware.
- **Zustand** (Gerät → Einstellungen, oben): was das Gerät zuletzt gemeldet hat: Akku, Dock oder Akku, Netz,
  Bildschirm, offener Chat, zuletzt gelesenes Buch und ob eine Frage aufs Netz wartet. Ist die Firmware älter als Hub
  oder Update-Quelle, steht dort „veraltet“. Das ist nur eine Anzeige.
- **Startbildschirm** (Gerät → Einstellungen, unten): wie viele *Letzte Chats* der Start zeigt (keine bis 4) und welche
  Funktionskacheln erscheinen (Meeting, Chats, Notizen, Bücher, Werkstatt). *Mitteilungen* folgt dem Schalter
  *Mitteilungen zeigen*. Sind alle Kacheln aus, entfällt die Überschrift *Funktionen*.
- **Akkuverlauf** (neben dem Zustand): Akkustand der letzten 7 Tage als Linie. Überfahren zeigt Wert und Zeit.
- **Bildschirm:** *Bildschirm anfordern* bittet das Gerät um ein Bild seines Bildschirms. Es schickt das Bild beim
  nächsten Abgleich (bis zu 5 Minuten). Ohne Anforderung nimmt der Hub kein Bild an. Das Bild zeigt, was gerade auf dem
  Gerät steht, also auch Chat-Inhalte; es liegt nur im Hub.
- **Mehrere Geräte:** Sind mehrere Geräte gekoppelt, wählt oben rechts eine Auswahl das Gerät. Zustand, Akku,
  Bildschirm, Einstellungen und Wörter gelten dann je Gerät. Alle Geräte nutzen bisher dasselbe OpenWebUI-Konto
  (eigene Konten je Nutzer sind geplant).
- **Eigene Wörter:** die Wörter, die das Gerät gelernt hat, mit Häufigkeit und Suchfeld. ✕ vergisst ein Wort samt
  seinen Wortfolgen, *Alle vergessen* setzt den gelernten Wortschatz zurück. Gelöscht wird beim nächsten Abgleich auf
  dem Gerät.

Technisch: `GET /api/device/settings` (gewünschte Werte mit Revisionsnummer), `POST /api/device/report` (Gerät meldet
Version, Einstellungen, Wörter und Zustand; die Antwort enthält zu vergessende Wörter und ob ein Bildschirmbild
gewünscht ist), `POST /api/device/words/forget`, `GET /api/device/battery`, `POST /api/device/snapshot/request`,
`POST /api/device/snapshot` (PNG oder 4-Bit-Graustufen lauflängenkodiert), `GET /api/device/snapshot.png`,
`GET /api/devices`. Welches Gerät gemeint ist, erkennt der Hub am Kopplungsschlüssel des Geräts; die Hub-Oberfläche
wählt es mit `?device=`. Die Logik auf dem Gerät steht in `core/hub_sync` und `ui/ui_hubsync.cc`.

**Abgleich am echten Gerät:** alle 5 Minuten, kurz nach dem Aufwachen und nicht im Standby: Schnellstart-Kacheln,
Einstellungen (nur neuere Revision), dann der Bericht. Ohne Netz versucht es das Gerät nach einer Minute erneut.

## Ersteinrichtung

Ein neues Gerät (oder eins nach „Verbindung zurücksetzen“) startet ein eigenes WLAN **OWUI-Ink-XXXX**. Name und
Passwort stehen als QR-Code auf dem Display.

1. Mit dem Handy den QR-Code scannen bzw. dem WLAN beitreten. Die Einrichtungsseite öffnet sich von selbst, sonst
   `http://192.168.4.1` aufrufen.
2. Heim-WLAN aus der Liste wählen (oder den Namen eintragen) und das Passwort eingeben.
3. Verbindung zu OpenWebUI, auf einem von zwei Wegen:
   - **Mit Hub koppeln (empfohlen):** Im Hub unter *Gerät koppeln* auf „Code erzeugen“ tippen. Dort die Adressen
     prüfen, dann die Hub-Adresse und den sechsstelligen Code auf der Einrichtungsseite eintragen. Das Gerät bekommt
     OpenWebUI-Adresse, Zweitadresse und API-Schlüssel vom Hub, dazu einen eigenen Hub-Zugang. Der Code gilt
     10 Minuten und nur einmal; nach 5 falschen Versuchen verfällt er.
   - **Mit Hub koppeln, Hub mit Konten:** Hub-Adresse eintragen, das Code-Feld leer lassen. Das Gerät zeigt einen Code
     wie `K7QM-4XPA`. Diesen Code im Hub unter *Konto → Gerät hinzufügen* eingeben. Danach spricht das Gerät über den
     Hub mit OpenWebUI, mit deinem Konto. Siehe [konten.md](konten.md).
   - **Selbst eintragen:** OpenWebUI-Adresse, optional eine Adresse für unterwegs, und den API-Schlüssel
     (OpenWebUI → Einstellungen → Konto → API-Schlüssel).
4. „Verbinden“: Das Gerät tritt dem WLAN bei, holt die Modellliste und prüft dabei den Schlüssel. Bei einem Fehler
   zeigt die Seite das betroffene Feld, z. B. „API-Schlüssel ungültig“ oder „Code falsch“. Ist OpenWebUI gerade nicht
   erreichbar, lässt sich mit „Trotzdem speichern“ fortfahren.
5. Danach startet das Gerät neu und verbindet sich. Bis zu 5 WLANs werden gespeichert; das neueste wird zuerst
   versucht.

Adressen ohne `http://`/`https://` werden ergänzt: Für Adressen im Heimnetz (z. B. `192.168.…`, `.local`, `.lan`,
`.fritz.box`, Namen ohne Punkt) gilt `http://`, sonst `https://`.

**Ansehen und zurücksetzen:** *Einstellungen → Einrichtung* zeigt OpenWebUI-, Unterwegs- und Hub-Adresse.
„Verbindung zurücksetzen“ (zweimal tippen) löscht Adressen, Schlüssel und WLANs und startet die Einrichtung neu.

> Hinweis: Beim Koppeln kommt der API-Schlüssel vom Hub. Mit einer `http://`-Hub-Adresse im Heimnetz geht er
> unverschlüsselt durchs WLAN. Unterwegs oder in fremden Netzen nur über `https://` koppeln.

## Verbindung prüfen (Hub)

Die Hub-Karte **Verbindung prüfen** testet die im Hub hinterlegte OpenWebUI mit dem Geräteschlüssel. Geprüft werden:
erreichbar und Version, Schlüssel, Modelle und Assistenten, Bildverständnis, Spracherkennung, Vorlesen, Chats und
Notizen. Optional stellt sie eine echte Testfrage. Jede Zeile zeigt ✓ oder ✗ mit Dauer und Hinweis.

Dasselbe von der Kommandozeile:
```bash
cd hub && OWUI_API_KEY=sk-… python -m app.selftest https://openwebui.example --ask
```
Der Hub nimmt dafür `OWUI_INK_DEVICE_API_KEY`, falls gesetzt, sonst `OWUI_API_KEY`. So kann das Gerät einen eigenen
Schlüssel mit weniger Rechten bekommen.

**Geschwindigkeit vergleichen:** Nach der Prüfung lassen sich bis zu 4 Modelle oder Assistenten wählen. Der Hub stellt
jedem dieselbe Frage und zeigt die Zeit bis zum ersten Wort und bis zur fertigen Antwort. Von der Kommandozeile:
```bash
cd hub && OWUI_API_KEY=sk-… python -m app.selftest https://openwebui.example --speed=modell-a,modell-b
```

## Schnelle Antworten

Am meisten bringt ein **eigener Assistent fürs Gerät** in OpenWebUI (*Arbeitsbereich → Modelle → Neu*):
- Basismodell ohne Denkmodus (Denkmodelle brauchen oft Sekunden bis zum ersten Wort).
- Kurzer Systemprompt fürs Vorlesen, z. B. „Antworte knapp in höchstens 3–4 Sätzen, die Antwort steht im ersten Satz.
  Keine Tabellen, Überschriften oder Links.“
- Werkzeuge, Websuche und Wissen aus; für solche Fragen einen zweiten Assistenten nehmen und am Gerät wechseln.
- In OpenWebUI unter *Admin → Einstellungen → Oberfläche* ein schnelles **Aufgabenmodell** für Titel und
  Antwortvorschläge.

**Werkzeuge (z. B. Lexikon, Wetter):** Das Gerät fragt wie die Weboberfläche im Chat-Ablauf (Chat- und
Nachrichten-ID, `session_id`); OpenWebUI führt die Werkzeuge dann selbst aus. Das Gerät schickt die Werkzeuge mit,
die **am Assistenten** eingetragen sind (*Arbeitsbereich → Modelle → Werkzeuge*). Werkzeuge, die man in der
Weboberfläche nur für einen einzelnen Chat einschaltet, kennt das Gerät nicht. Werkzeuge, die einen Rückkanal zum
Browser brauchen (Rückfragen, Direct-Tools, Code im Browser), gehen am Gerät nicht. Die Messungen im Hub
(Testfrage, Geschwindigkeit) fragen ohne Chat: Ruft ein Assistent dort ein Werkzeug auf, zeigt der Hub das an,
statt es als Fehler zu werten.

**Standard-Assistent festlegen** (zwei Wege, beide bleiben über Neustarts erhalten):
- **Am Gerät:** Assistentenname oben links antippen → Assistent wählen. Das Gerät merkt sich die Wahl.
- **Im Hub:** *Gerät einstellen → Standard-Assistent* wählen und „An das Gerät senden“. Läuft gerade kein Gespräch,
  gilt er sofort, sonst ab dem nächsten neuen Chat. Eine spätere Wahl am Gerät geht wieder vor.

Das Gerät selbst hilft so mit:
- **Relay über den Hub:** Ist ein Hub gekoppelt, liest der Hub die laufende Antwort direkt neben OpenWebUI mit
  (alle 0,15 s) und schickt dem Gerät über **eine** Verbindung nur die laufende Nachricht. Ohne Hub fragt das Gerät
  selbst alle 0,4 s den ganzen Chat ab. Fällt das Relay aus, fragt das Gerät nahtlos selbst weiter.
- **Verbindungen bleiben offen:** HTTPS-Verbindungen werden wiederverwendet; nach einer Pause geht der Aufbau dank
  TLS-Session-Ticket schneller. Beim Drücken der Sprechtaste und beim Öffnen der Tastatur baut das Gerät die
  Verbindung schon auf.
- **Früher Ton:** Ist der erste Satz lang, beginnt das Vorlesen schon am ersten Komma (ab 40 Zeichen).

## Bluetooth-Tastatur

*(Bedienlogik fertig und getestet, der Bluetooth-Treiber kommt mit der Hardware, siehe `hardware.md`.)*

- Lostippen öffnet in der Unterhaltung das Textfeld. **Enter** sendet, **Esc** wirkt wie HOME, **Pfeile** und
  **Bild↑/↓** blättern. Auf dem Standby-Bildschirm weckt jede Taste nur.
- Deutsche Belegung (QWERTZ, Umlaute, ß, AltGr für @ € { [ ] } \ ~ |) oder US-Belegung, je nach Sprache des Geräts.
- Medientasten: Lautstärke ±, **Play/Pause** startet eine Frage ohne Taste (Freihand, siehe unten) bzw. sendet sie.

## Freihand fragen

Freihand nimmt auf, bis man eine Pause macht: Nach 0,9 s Stille wird gesendet, ohne Sprache bricht es nach 6 s ab,
spätestens nach 20 s wird gesendet. Auf dem Display steht dabei „Ich höre zu – einfach sprechen, eine Pause sendet“.
Auslöser ist heute Play/Pause einer Bluetooth-Tastatur. Später kommt das Aktivierungswort im Dock hinzu
(`ideen.md`, Abschnitt 5).
