# Konten: ein OpenWebUI-Konto pro Person

Ohne Konten nutzen alle Geräte eines Hubs denselben OpenWebUI-Schlüssel (`OWUI_API_KEY`) und damit dieselben Chats,
Notizen und Assistenten. Mit **Konten** meldet sich jede Person im Hub mit ihrem eigenen OpenWebUI-Konto an und koppelt
ihre Geräte selbst. Jedes Gerät sieht dann nur die Chats seiner Person.

## Einschalten

Im Stack setzen:

| Variable | Wert | Zweck |
|---|---|---|
| `OWUI_INK_ACCOUNTS` | `on` | Konten einschalten |
| `OWUI_INK_SECRET_KEY_FILE` | z. B. `/run/secrets/owui_ink_secret` | Schlüssel, mit dem der Hub die OpenWebUI-Zugänge verschlüsselt (empfohlen als Docker-Secret, beliebiger langer Text). Alternativ `OWUI_INK_SECRET_KEY`. Ohne beides legt der Hub `settings/secret.key` im Datenvolume an (nur für den Hub lesbar) |

`OWUI_API_KEY` bleibt nötig. Den Hub-Schlüssel nutzen weiterhin die Verbindungsprüfung, die Anmeldung mit dem
Hub-Passwort und alte Geräte, die noch ohne Konto gekoppelt sind. `OWUI_INK_HUB_PASSWORD` gilt weiter als Zugang für die Verwaltung
(Benutzer `admin`).

**Den Hub nur über https erreichbar machen.** Die Anmeldung schickt das OpenWebUI-Passwort an den Hub. Der Hub setzt das
Sitzungs-Cookie nur über https als `Secure`. Hinter einem Reverse-Proxy muss dieser `X-Forwarded-Proto: https` setzen.

## Ablauf

1. **Anmelden:** Den Hub öffnen und sich mit E-Mail und Passwort des OpenWebUI-Kontos anmelden. Der Hub prüft das
   einmal bei OpenWebUI und speichert das Passwort nicht. Konten, die in OpenWebUI noch „ausstehend“ sind, kommen
   nicht hinein.
2. **Zugang einrichten** (Konto → *Zugang für deine Geräte*). Es gibt drei Wege:
   - **Schlüssel anlegen:** OpenWebUI erzeugt einen neuen API-Schlüssel für das Konto. Ein vorhandener wird dabei
     **ersetzt**, denn OpenWebUI kennt nur einen Schlüssel je Konto und gibt einen bestehenden nicht mehr heraus.
   - **Eigenen Schlüssel eintragen:** einen vorhandenen `sk-…`-Schlüssel einfügen. Der Hub prüft das in zwei
     Schritten:
     - **Aktueller Schlüssel:** Es muss der aktuelle API-Schlüssel dieses Kontos sein. OpenWebUI kennt je Konto nur
       einen; der Hub vergleicht mit dem Hinweis `sk-…abcd`, den OpenWebUI zeigt.
     - **Angenommen:** OpenWebUI muss den Schlüssel annehmen.

     Ein älterer, inzwischen ersetzter Schlüssel wird abgelehnt.
   - **Anmeldung nutzen:** geht ohne API-Schlüssel, etwa wenn der Admin sie für normale Nutzer abgeschaltet hat. Läuft
     ab (OpenWebUI-Standard: 4 Wochen). Der Hub zeigt das 5 Tage vorher an; eine neue Anmeldung im Hub verlängert es.
3. **Gerät koppeln:**
   - Auf der Einrichtungsseite des Geräts „Mit Hub koppeln“ wählen.
   - Die Hub-Adresse eintragen und das Code-Feld **leer lassen**.
   - Das Gerät zeigt dann groß einen Code wie `K7QM-4XPA`.
   - Im Hub unter *Konto → Gerät hinzufügen* den Code eingeben und *Koppeln* drücken.

   Das Gerät erfährt die Bestätigung von selbst, speichert die Verbindung und startet neu.
4. **Entfernen:** Unter *Meine Geräte* → *Entfernen*. Das Hub-Token des Geräts gilt sofort nicht mehr.

## Was wem gehört

| | Nutzer | Admin |
|---|---|---|
| Eigene Geräte: Zustand, Akku, Bildschirmbild, Einstellungen, Wörter | ja | ja, aber nur die eigenen |
| Geräte anderer Nutzer | nein | nein |
| Virtuelles Gerät im Browser | ja, mit eigenem Konto | ja |
| Fotos vom Handy | nur an die eigenen Geräte | ja |
| Bücher lesen | ja (gemeinsame Bibliothek) | ja |
| Bücher hochladen, Ordner, Schnellstart-Kacheln | nein | ja |
| Mitteilungen: eigene Quellen, Kanäle, Ruhezeit | ja (die eigenen) | ja (die eigenen) |
| Werkstatt, System, Updates, Einrichtung alter Geräte | nein | ja |

**Mitteilungen je Person:** Der Hub fragt OpenWebUI für jedes Konto mit hinterlegtem Zugang einzeln ab, mit dem
Zugang dieser Person. Jede Person bekommt damit ihre eigenen Automationen, Kanäle und ihren eigenen Posteingang,
auf ihren Geräten und im Hub unter *Inhalte → Mitteilungen*. „Gelesen“ und Antworten in Kanälen gehen mit ihrem
Zugang an OpenWebUI. Ohne Zugang bleibt die Liste leer.

Admin ist, wer in OpenWebUI die Rolle *admin* hat, oder wer sich mit dem Hub-Passwort meldet. Eine geänderte Rolle in
OpenWebUI gilt im Hub ab der nächsten Anmeldung.

## Sicherheit

- **Passwort:** geht nur zur Anmeldung an OpenWebUI und wird weder gespeichert noch protokolliert. Fehlversuche sind
  begrenzt: 5 je E-Mail in 15 Minuten.
- **IP-Sperre:** Nach 5 Fehlanmeldungen in 15 Minuten wird die Adresse gesperrt, für 60 Minuten
  (`OWUI_INK_BLOCK_MINUTES`). Als Fehlanmeldung zählen ein falsches Hub-Passwort, eine falsche OpenWebUI-Anmeldung und
  ein falscher Kopplungscode. Die Sperre gilt für den ganzen Hub und übersteht einen Neustart. Siehe
  [IP-Sperre](portainer.md#ip-sperre-nach-fehlanmeldungen).
- **OpenWebUI-Zugang:** liegt verschlüsselt (Fernet) in `settings/users.json` und verlässt den Hub nie. Das Gerät
  bekommt nur ein eigenes Hub-Token. Über den Hub erreicht es nur die freigegebenen OpenWebUI-Pfade. Löschen ist dabei
  nur für einzelne Chats und Notizen möglich.
- **Sitzungen:** Cookie `HttpOnly`, `SameSite=Strict`, über https `Secure`, 30 Tage gültig. Im Hub ist nur ein Hash
  gespeichert. Änderungen brauchen zusätzlich den Header `X-OWUI-Ink`; fremde Seiten können ihn nicht setzen.
- **Kopplung:**
  - Der Code hat 8 Zeichen ohne verwechselbare Zeichen, gilt 10 Minuten und ist nur einmal abholbar.
  - Falsche Codes sind begrenzt: 10 je Sitzung in 15 Minuten.
  - Je Adresse sind höchstens 5 Kopplungen gleichzeitig offen.
  - Das Gerät fragt mit einem eigenen geheimen Schlüssel nach, nicht mit dem angezeigten Code.
  - **Nur Codes vom eigenen Gerät eingeben.** Wer einen fremden Code bestätigt, gibt dem fremden Gerät Zugang zu den
    eigenen Chats.
- **Protokoll:** `settings/audit.log` hält Anmeldungen, Fehlversuche, Sperren, Kopplungen, Entfernen und geänderte Zugänge fest
  (ohne Geheimnisse).
- **Gerät verloren:** Im Hub entfernen. Das Gerät hat keinen OpenWebUI-Schlüssel, der weiter gälte.

## Zwei-Faktor-Anmeldung (MFA)

Verlangt OpenWebUI für ein Konto MFA (Authenticator-App), fragt der Hub nach dem Passwort den Code ab:

1. E-Mail und Passwort eingeben.
2. Den 6-stelligen Code aus der Authenticator-App eingeben. Ohne Handy geht auch ein Wiederherstellungscode
   (Schalter *Wiederherstellungscode verwenden*).

- **Prüfung bei OpenWebUI:** Der Hub prüft den Code nicht selbst, er reicht ihn an OpenWebUI weiter. Die
  Challenge von OpenWebUI bleibt im Hub und gilt nur einmal.
- **Falsche Codes:** zählen als Fehlanmeldung (IP-Sperre). Nach 3 falschen Codes beginnt die Anmeldung von vorn.
- **MFA noch nicht eingerichtet:** Verlangt OpenWebUI MFA, das Konto hat es aber noch nicht eingerichtet, meldet der
  Hub das. Einrichten geht nur in OpenWebUI selbst.
- **Zugang für die Geräte:** Am besten mit **Schlüssel anlegen** oder **Eigenen Schlüssel eintragen**. API-Schlüssel
  laufen ohne MFA-Abfrage weiter. **Anmeldung nutzen** läuft nach einigen Wochen ab und braucht dann eine neue Anmeldung
  mit Code.
- **Geräte:** Die Geräte selbst melden sich nie mit Passwort oder Code an, sie koppeln über den Hub.

## Vom Hub-Passwort zum eigenen Konto

Wer den Hub vorher mit dem Hub-Passwort (`admin`) geöffnet hat, ist im Browser weiter so angemeldet. Der Browser
schickt das Passwort mit, bis er geschlossen wird. Unter **Konto** steht dann „Mit dem Hub-Passwort angemeldet“.

- **Mit OpenWebUI-Konto anmelden** öffnet die Anmeldung. Die Konto-Sitzung geht danach vor; der Hub zeigt deine
  Geräte, Chats und Mitteilungen. OpenWebUI-Admins behalten dabei die Verwaltung.
- **Abmelden** beendet die Konto-Sitzung. Schickt der Browser noch das Hub-Passwort, bist du danach wieder als
  `admin` in der Verwaltung.
- **Ganz abmelden** (auch vom Hub-Passwort): Browser schließen oder den Hub in einem privaten Fenster öffnen. Ein
  Hub-Passwort lässt sich von der Seite aus nicht löschen; das verwaltet der Browser.

## Grenzen (noch offen)

- **Bücher** sind eine gemeinsame Bibliothek; der Lesestand gilt je Gerät.
- **Alte Geräte** (vor den Konten gekoppelt) gelten weiter als Geräte der Verwaltung mit dem Hub-Schlüssel. Wer sie
  einer Person zuordnen will, koppelt sie neu: Einrichtung zurücksetzen, dann wie oben beschrieben.
