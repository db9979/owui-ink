# OpenWebUI API – Kompatibilitätsmatrix für das ESP32-Gerät

Stand: 2026-12-13. Alle Aussagen wurden gegen eine echte Installation geprüft. Als Upstream-LLM, STT, TTS, Bildgenerierung und SearXNG lief ein lokaler OpenAI-kompatibler Mock. Wo etwas nur aus dem Quellcode abgeleitet ist, steht das ausdrücklich dabei.

| | |
|---|---|
| Getestete Version | **open-webui 0.14.0** (PyPI, `pip install open-webui`), Python 3.11 |
| Auth-Modus | `WEBUI_AUTH=True`, `ENABLE_API_KEYS=True` (**Plural!** `ENABLE_API_KEY` gibt es in 0.14 nicht) |
| Function Calling (Default) | `native` |
| Gerätezugang | API-Key `sk-…` als `Authorization: Bearer sk-…` |

**Praxistest 2026-12-13:** Die echte Instanz des Projektinhabers meldet **OpenWebUI 0.14.0**, also dieselbe Version
wie oben; sie antwortet öffentlich in etwa 0,8 s. Die Prüfungen mit Schlüssel laufen mit dem Selbsttest im Hub
(*Verbindung prüfen*) bzw. `python -m app.selftest`.

Legende: ✅ funktioniert wie erwartet · ⚠️ funktioniert mit Einschränkung/Überraschung · ❌ geht mit API-Key nicht

---

## 1. Matrix

| Endpoint | Method | Auth | Request | Response | Status | Hinweise für das Gerät |
|---|---|---|---|---|---|---|
| `/health` | GET | keine | – | `{"status":true}` | ✅ | Für Erreichbarkeits-Check |
| `/api/version` | GET | keine/Key | – | `{"version":"0.14.0","deployment_id":""}` | ✅ | Versionsprüfung beim Boot |
| `/api/config` | GET | ⚠️ | – | Reduzierte, unauthentifizierte Sicht (`name`, `version`, `features.auth`, `enable_websocket` …) | ⚠️ | Wertet nur JWT/Cookie aus. Ein `sk-` wird als „nicht eingeloggt“ behandelt, Audio-/Feature-Flags fehlen deshalb. Für das Gerät nicht nötig |
| `/api/v1/auths/signup` | POST | keine | `{name,email,password}` | `{token (JWT), id, role, permissions…}` | ✅ | Erster User wird Admin. Danach ist `enable_signup` false |
| `/api/v1/auths/signin` | POST | keine | `{email,password}` | wie signup | ✅ (Code) | Einziger Weg zu einem JWT (für Socket.IO). JWT läuft per Default nach `JWT_EXPIRES_IN=4w` ab |
| `/api/v1/auths/api_key` | POST | JWT | – | `{"api_key":"sk-…"}` | ✅ | Erzeugt/ersetzt den Key des Users. Nicht-Admins brauchen die Permission `features.api_keys` (Default **false**, `USER_PERMISSIONS_FEATURES_API_KEYS=True` setzen) |
| `/api/v1/auths/api_key` | GET | JWT | – | `{"api_key":"sk-…cc39"}` (nur Hint) | ✅ | |
| `/api/v1/auths/` | GET | Key | – | `403 "A human session is required."` | ❌ | Auth/Session/MFA-Endpoints lehnen API-Keys ab. Für das Gerät irrelevant |
| `/api/models` | GET | Key | – | `{"data":[{id,name,owned_by,connection_type,preset?,info:{meta:{description,capabilities,voice,…},params:{}},…}]}` | ✅ | Workspace-Modelle erscheinen mit `preset:true` und `info.base_model_id`. `info.params` ist hier **leer** (System-Prompt wird nicht ausgeliefert). `info.meta.voice.voice` enthält die pro Modell konfigurierte TTS-Stimme |
| `/api/v1/models/create` | POST | Key (Admin oder `workspace.models`) | `{id,base_model_id,name,meta:{…,voice:{voice}},params:{system}}` | ModelModel | ✅ | Erscheint sofort in `/api/models` |
| `/api/v1/models/list` | GET | Key | – | `{"items":[…]}` mit vollem `params.system` | ✅ | **Nicht** `/api/v1/models/`: das liefert die SPA-HTML mit 200 (siehe Risiken) |
| `/api/v1/models/model?id=…` | GET | Key | – | einzelnes Modell inkl. `params` | ✅ | |
| `/api/chat/completions` (direkt) | POST | Key | OpenAI-Body `{model,messages,stream}` | OpenAI-SSE bzw. OpenAI-JSON | ✅ | System-Prompt des Workspace-Modells wird serverseitig ergänzt. Keine Persistenz, keine Follow-ups, keine Status-Events |
| `/api/chat/completions` + `parent_id:null` + `id` + `user_message` | POST | Key | siehe §2 | non-stream: OpenAI-JSON · **stream: Body `null`** | ⚠️ | Server legt den Chat selbst an (sichtbar in der Web-UI), Titel und Follow-ups nur mit `background_tasks`. **Die `chat_id` steht nicht in der Antwort.** Bei `stream:true` kommt nur `null` (`application/json`) |
| `/api/chat/completions` + `chat_id` + `parent_id` + `id` + `user_message` | POST | Key | siehe §2 | wie oben | ✅/⚠️ | Folge-Turn in bestehendem Chat. Server lädt die History aus der DB (die geschickten `messages` zählen nur für den System-Prompt). `stream:true` → `null` |
| `/api/chat/completions` + `chat_id` **ohne** `id` | POST | Key | | `409 "Message already exists or has an invalid ID."` | ❌ | `id` (Assistant-Message-ID) ist Pflicht, sobald `chat_id` gesetzt ist |
| `/api/chat/completions` + `chat_id` + `id` + `session_id` | POST | Key | | sofort `{"status":true,"run_ids":[…],"chat_id":"…"}` | ✅ | **Asynchroner Modus**: Antwort läuft im Hintergrund, Inhalt nur via Socket.IO oder DB-Polling. Nur hier werden Builtin-Tools (Websuche, Bildgen, …) injiziert **und** serverseitig ausgeführt |
| `/api/v1/chats/{id}/runs` | GET | Key | – | `{"run_ids":[…]}` | ✅ | Leere Liste = fertig. Brauchbar fürs Polling |
| `/api/v1/chats/{id}/runs/cancel` | POST | Key | – | | ✅ (Code) | Abbruch per Taste am Gerät |
| `/api/v1/system_model/follow_up/completions` | POST | Key | `{model,messages}` | OpenAI-JSON, `content` = JSON-String `{"follow_ups":[…]}` | ✅ | Follow-ups ohne Chat-Persistenz |
| `/api/v1/system_model/title/completions` | POST | Key | `{model,messages}` | analog | ✅ (Code) | |
| `/api/v1/audio/transcriptions` | POST | Key (Admin oder `chat.stt`) | multipart `file`, optional `language` | `{"text":"Hallo Welt","filename":"<uuid>.wav"}` | ✅ | Content-Type des Parts **muss** `audio/*` (oder `video/webm`) sein, die Endung muss in `mp3,wav,m4a,webm,ogg,flac,mp4,mpga,mpeg` liegen. Details §4 |
| `/api/v1/audio/speech` | POST | Key (Admin oder `chat.tts`) | JSON `{input, voice?, model?, response_format?}` | Binary, `content-type: audio/mpeg`, `content-length` gesetzt, ETag | ⚠️ | `voice`/`model` optional (Default aus Config `alloy`/`tts-1`). **Content-Type ist immer `audio/mpeg`**, auch bei `response_format:"wav"`. Die Modell-Stimme (`meta.voice`) wird **nicht** automatisch angewendet, das Gerät muss sie mitschicken. Ergebnis wird serverseitig gecacht (Hash über Body) |
| `/api/v1/audio/voices` | GET | Key | – | `{"voices":[{"id":"alloy","name":"alloy"}]}` | ✅ | Bei Engine `openai` leitet OWUI an `{base}/audio/voices` des Upstreams weiter (Mock). Bei echtem OpenAI kommt die statische Liste |
| `/api/v1/audio/models` | GET | Key | – | `{"models":[]}` | ⚠️ | Mit Engine `openai` und Custom-Base-URL leer, für das Gerät unbrauchbar |
| `/api/v1/audio/config` | GET | Key (Admin) | – | volle Audio-Config **inkl. Upstream-API-Keys** | ⚠️ | Admin-only. Das Gerät sollte keinen Admin-Key tragen (Security) |
| `/api/v1/chats/new` | POST | Key | `{"chat":{title,models,history:{messages:{},currentId},messages:[]}}` | ChatResponse mit `id` | ✅ | Liefert die `chat_id`, die man danach an `/api/chat/completions` übergibt |
| `/api/v1/chats/{id}` | POST | Key | `{"chat":{…teilweise…}}` | ChatResponse | ✅ | **Merge-Update** (nur übergebene Keys werden ersetzt, `history` bleibt erhalten, wenn nicht mitgeschickt) |
| `/api/v1/chats/{id}` | GET | Key | – | `{id,title,chat:{history:{messages,currentId},…},…}` | ✅ | Assistant-Message enthält `content`, `output[]` (Responses-Format inkl. Tool-Calls), `followUps`, `files` (Bilder), `statusHistory`, `done`, `usage` |
| `/api/v1/chats/` bzw. `/api/v1/chats/?page=1` | GET | Key | – | `[{id,title,updated_at,created_at,active,…}]` | ✅ | Neueste zuerst |
| `/api/v1/files/` | POST | Key | multipart `file` | FileModel (`id`, `meta.content_type`, …) | ✅ | Upload für Vision/Dateien. Content-Type im Part setzen, sonst `application/octet-stream` |
| `/api/v1/files/{id}/content` | GET | **Key Pflicht** | – | Binary mit korrektem Content-Type (z. B. `image/png`) | ✅ | Ohne Auth `401`. Das Gerät muss Bilder mit `Authorization`-Header laden, öffentliche URLs gibt es nicht |
| `/api/v1/images/generations` | POST | Key | `{"prompt":"…"}` | `[{"id","url":"/api/v1/files/<id>/content","name","content_type"}]` | ✅ | Direkte Bildgenerierung ohne Chat |
| `/api/v1/notes/?page=N`, `/pinned`, `/search?query=&page=` | GET | Key (Recht `notes`) | – | Liste `[{id,title,data:{content:{md}},is_pinned,updated_at}]`, Suche `{items,total}` | ✅ (0.12) | `updated_at` in **Nanosekunden**; `md` in Listen gekürzt |
| `/api/v1/notes/create`, `/{id}/update` | POST | Key | `{title, data:{content:{md, html}}}` | NoteModel | ✅ (0.12) | Gerät schickt `md` und einfaches `html` (die Weboberfläche zeigt `html`) |
| `/api/v1/notes/{id}` · `/{id}/pin` · `/{id}/delete` | GET · POST · DELETE | Key | – | NoteModel · NoteModel · `true` | ✅ (0.12) | Pin schaltet um |
| `/api/chat/completions` mit Bild | POST | Key | `user_message.files:[{type:"image",url:"data:…"}]` + `messages[].content:[{type:"text"},{type:"image_url"}]` | wie oben | ✅ (0.12) | Fragen zu Fotos; Modell braucht `info.meta.capabilities.vision` |
| Socket.IO `/ws/socket.io` | WS | **nur JWT** | `auth:{token}` + `user-join` | Events `events` | ⚠️/❌ | Mit `sk-` klappt der Connect, aber `user-join` gibt `None` zurück und es kommen keine Events. Für Echtzeit-Events braucht das Gerät ein JWT (signin, läuft ab) |

---

## 2. Chat-Completion: Modi und ihr Verhalten

Was `POST /api/chat/completions` tut, hängt allein an diesen Feldern im Body (`open_webui/main.py: chat_completion`):

| Modus | Felder | Antwort HTTP | Persistenz (Web-UI-Historie) | Builtin-Tools (web_search, generate_image, …) | Server führt Tool-Calls aus | Follow-ups/Titel | Status-Events |
|---|---|---|---|---|---|---|---|
| **A: Direkt** | nur `model`, `messages`, `stream` | SSE bzw. JSON (OpenAI) | nein | nein | nein (Tool-Calls kommen roh beim Client an) | nein | nein |
| **A': Direkt + `session_id`** | + `session_id:"beliebig"` (ohne `chat_id`) | SSE/JSON | nein | **ja, injiziert** | **nein** → Client bekommt `tool_calls` für `search_web` usw. roh | nein | nein |
| **B: Server-Chat synchron** | `parent_id:null` (neu) **oder** `chat_id`+`parent_id`, dazu `id`, `user_message`, optional `background_tasks` | non-stream: volles OpenAI-JSON (ohne `chat_id`) · stream: **`null`** | ja | nein (keine `session_id`) | nur für explizite `tool_ids` und nur auf dem Stream-Pfad | ja, wenn `background_tasks` gesetzt | nur in DB (`statusHistory`) |
| **C: Server-Chat asynchron** | wie B + `session_id` | sofort `{"status":true,"run_ids":[…],"chat_id":…}` | ja | ja | ja | ja | via Socket.IO + DB |

Feldsemantik (aus dem Code, im Test bestätigt):

- `parent_id: null` ohne `chat_id` → neuer Chat, `chat_id = uuid4()` serverseitig. `parent_id` fehlt ganz → „legacy caller, no chat management“.
- `id` = ID der Assistant-Message, die der Client vorab vergibt. `user_message` = vollständiges User-Message-Objekt (`id`, `role`, `content`, `parentId`, `childrenIds`, `timestamp`).
- `background_tasks: {"title_generation":true,"follow_up_generation":true}` (optional `"tags_generation":true`) aktiviert Titel und Follow-ups. Ohne dieses Feld gibt es keine Follow-ups, und der Titel bleibt „New Chat“.
- `params.function_calling: "legacy"` schaltet zurück auf prompt-basiertes Tool-Calling. Nur dann greifen `features.web_search` und `features.image_generation` als „erzwungene“ Vorverarbeitung.
- `features.voice: true` hängt einen Voice-Mode-System-Prompt an, falls in der Admin-Config aktiviert.

### Beispiel Modus B (getestet, wird in der Web-UI angezeigt)

```json
POST /api/chat/completions
{
  "model": "ink-assistant",
  "stream": false,
  "parent_id": null,
  "id": "asst-c2",
  "user_message": {"id":"user-c2","role":"user","content":"Hallo C2","parentId":null,"childrenIds":[],"timestamp":1797164000},
  "messages": [{"role":"user","content":"Hallo C2"}],
  "background_tasks": {"title_generation": true, "follow_up_generation": true}
}
```

Das Ergebnis in `GET /api/v1/chats/{id}`: `title:"<generiert>"`, `history.currentId:"asst-c2"`, Assistant-Message mit `content`, `output[]`, `followUps:[…]`, `done:true`.

---

## 3. Empfohlener Aufrufweg für das Gerät

### 3.1 Basis-Flow (einfach, robust, ohne Socket) – empfohlen für v1

1. `POST /api/v1/audio/transcriptions` (multipart, `file=@rec.wav;type=audio/wav` oder `rec.ogg;type=audio/ogg`, `language=de`) → `text`.
2. Beim ersten Turn einer Sitzung: `POST /api/v1/chats/new` mit `{"chat":{"title":"Gerät","models":["<model>"],"history":{"messages":{},"currentId":null},"messages":[]}}` → `chat_id` merken. (Grund: Modus B mit `parent_id:null` gibt die `chat_id` nicht zurück.)
3. `POST /api/chat/completions` mit `stream:false`, `chat_id`, `parent_id` (beim ersten Turn `null`, danach die letzte Assistant-ID), `id` (neue UUID), `user_message`, `messages:[{role:user,content}]`, `background_tasks:{follow_up_generation:true,title_generation:true}` → volles OpenAI-JSON, Text in `choices[0].message.content`.
   Das Gerät muss keine History mitschicken, der Server lädt sie aus der DB.
4. Antworttext für die Sprachausgabe von Markdown befreien (`**`, Listen, `![x](url)`-Bilder herausfiltern), dann `POST /api/v1/audio/speech` `{input, voice:<info.meta.voice.voice des Modells>}` → MP3.
5. Optional, für Follow-ups und Bilder: `GET /api/v1/chats/{chat_id}` → `history.messages[<id>].followUps`, `.files[]` (Bild-URLs `/api/v1/files/<id>/content`, mit API-Key laden).

Der Chat erscheint damit ganz normal in der Web-UI-Historie, inklusive Titel und Follow-ups.

Einschränkung: kein Token-Streaming. Für eine Sprachausgabe ist das vertretbar, weil TTS ohnehin auf ganze Sätze wartet.

### 3.2 Streaming ohne Persistenz

Modus A mit `stream:true` liefert sauberes OpenAI-SSE (`data: {...}\n\n`, abschließend `data: [DONE]`). Eignet sich, wenn die Latenz bis zum ersten Satz zählt. Persistieren müsste das Gerät dann selbst: `POST /api/v1/chats/new` bzw. `POST /api/v1/chats/{id}` mit vollständiger `history` (der Weg der alten Web-UI). Das ist aufwendiger und fehleranfällig (`childrenIds`/`currentId` korrekt pflegen).

### 3.3 Volle Feature-Parität (Websuche/Tools/Bildgen wie in der Web-UI)

Nur Modus C (`chat_id`/`parent_id:null` + `id` + `session_id`) injiziert die Builtin-Tools **und** führt sie serverseitig aus. Die HTTP-Antwort enthält dann nur `run_ids`. Den Inhalt bekommt man auf zwei Wegen:

- **Polling (nur API-Key):** `GET /api/v1/chats/{chat_id}/runs` bis `run_ids == []`, danach `GET /api/v1/chats/{chat_id}`. Getestet: funktioniert. Die `chat_id` steht in der sofortigen Antwort. Als `session_id` reicht ein beliebiger String, aber dann schlagen Tools fehl, die einen Rückkanal zum Client brauchen (`ask_user`, Direct-Tools, Pyodide; Ursache: `event_caller` nutzt die Session).
- **Socket.IO:** Verbindung zu `/ws/socket.io` mit `auth:{token:<JWT>}`, danach `user-join`. Die echte `sid` als `session_id` schicken. Events kommen im Room `user:<id>` als `events` mit `{chat_id, message_id, data:{type, data}}`. Beobachtete Typen: `chat:active`, `chat:list`, `chat:title`, `response:completion` (Responses-API-Deltas: `response.output_text.delta`, `response.output_item.added/done`, `response.function_call_arguments.*`), `chat:completion` (Abschluss mit `done:true`, `output`, `usage`, `title`), `chat:message:follow_ups`. **API-Keys werden vom Socket nicht akzeptiert** (`user-join` → `None`, keine Events).

---

## 4. Audio-Details

**STT** (`routers/audio/__init__.py: transcription`, `utils/misc.py: strict_match_mime_type`):

| Datei / Part-Content-Type | Ergebnis |
|---|---|
| `test.wav` / `audio/wav` | ✅ 200 |
| `test.wav` / `audio/x-wav` | ✅ 200 |
| `test.wav` / ohne Typ (curl → `application/octet-stream`) | ❌ 400 „file format … not supported“ |
| `test.ogg` (Opus) / `audio/ogg` | ✅ 200 |
| `test.ogg` / `audio/ogg; codecs=opus` | ✅ 200 |
| `test.opus` / `audio/opus` | ❌ 400 „Invalid audio file extension“ (`.opus` nicht in der Allowlist) |
| `test.ogg` / `application/octet-stream` | ❌ 400 |

- Standard-Allowlist für Content-Types: `audio/*`, `video/webm` (`AUDIO_STT_SUPPORTED_CONTENT_TYPES` leer). Endungen: `AUDIO_STT_ALLOWED_EXTENSIONS` (Default siehe Matrix).
- OWUI wandelt per pydub/ffmpeg nach MP3 um, sobald der Codec nicht passt. Das betraf im Test **auch PCM-WAV**, außerdem Ogg/Opus. **Auf dem Server muss also ffmpeg installiert sein** (im offiziellen Docker-Image ist es dabei). Dateien über 20 MB werden komprimiert/gesplittet.
- Fürs Gerät: OGG/Opus mit Dateiname `*.ogg` und `type=audio/ogg` schicken (kleinster Upload), WAV als Fallback.

**TTS:** Antwort ist immer `audio/mpeg` mit `Content-Length`, Cache-Datei `<sha256>.mp3`. `response_format` wird an den Upstream durchgereicht, das Label bleibt aber `audio/mpeg`. Das Gerät sollte deshalb kein anderes Format anfordern oder das Format an den Magic Bytes erkennen.

---

## 5. Feature-Parität: Was bekommt ein API-Key-Client?

| Feature | Modus A (direkt, SSE inline) | Modus B (Server-Chat synchron) | Modus C (async + Socket/Polling) | Belegt durch |
|---|---|---|---|---|
| **System-Prompt/Workspace-Modell** | ✅ | ✅ | ✅ | Test (Mock-Log zeigt System-Message) |
| **Websuche** (`features.web_search`) | ❌ bei `native` (No-op). ✅ mit `params.function_calling:"legacy"`: Suche läuft, `sources` kommen als **erstes SSE-Event** bzw. als Top-Level-Key `sources` im JSON | wie A (legacy nötig) | ✅ als Tool `search_web`, serverseitig ausgeführt, Ergebnis in `output[]` (`function_call`/`function_call_output`) | Test W1–W3, T2 |
| **Tools** (`tool_ids`) | ⚠️ native: Tool-Spec wird zum LLM geschickt, die `tool_calls` kommen aber **roh beim Client an** und werden nicht ausgeführt. legacy: Server wählt und führt aus (prompt-basiert) | native: Ausführung nur bei `stream:true`, dann ist der HTTP-Body `null` | ✅ | Test T1 + Code (`non_streaming_chat_response_handler`: „Native tools only run on the streaming path“) |
| **Bildgenerierung** (`features.image_generation`) | ❌ (Handler bricht ohne `chat_id`+Event-Emitter ab) | ✅ nur mit `legacy`. Bild landet **nur in der DB** (`messages[id].files[]`), nicht in der HTTP-Antwort | ✅ als Tool `generate_image` | Test I1–I3, Code `chat_image_generation_handler` |
| Bildgenerierung direkt | `POST /api/v1/images/generations` ✅ | | | Test I4 |
| **Citations/Sources** | legacy-Websuche: `data: {"sources":[…]}` vor dem ersten Content-Chunk (nicht OpenAI-konform, ohne `choices`) | JSON: Top-Level-Key `sources` | im `output[]`/DB. Im Test war das Feld `sources` der Message leer | Test W2/W3/T2 |
| **Follow-ups** | ❌ (separat über `/api/v1/system_model/follow_up/completions` ✅) | ✅ mit `background_tasks`, in DB (`followUps`) | ✅ Socket `chat:message:follow_ups` + DB | Test |
| **Titel** | ❌ (separat `/api/v1/system_model/title/completions`) | ✅ mit `background_tasks` | ✅ `chat:title` | Test |
| **Status-Events** („Suche…“, „Creating image“) | ❌ werden nirgends ausgeliefert | nur in DB (`statusHistory`) | Socket + DB | Test I3 (`statusHistory`), Code `get_event_emitter_and_caller` |
| **Memory** | ✅ als Kontext-Injection, wenn `features.memory` und aktiviert (ohne Builtin-Tools) | ✅ | als Tool | nur Code |
| **Web-UI-Historie** | ❌ | ✅ | ✅ | Test |

**Kurzantwort:** Wer mit API-Key direkt per SSE arbeitet, bekommt *nicht* dieselben Features wie die Web-UI. Websuche mit Quellen geht inline nur über `function_calling:"legacy"`. Bildgenerierung, Follow-ups, Titel und Status hängen an `chat_id` + Message-`id` und kommen dann nicht im HTTP-Stream an, sondern in der DB bzw. über Socket.IO. Volle Parität (natives Tool-Calling mit serverseitiger Ausführung) gibt es nur im asynchronen Modus C. Sein Inhalt kommt nur über Socket.IO (dafür ist ein JWT nötig, ein API-Key reicht nicht) oder über DB-Polling an.

---

## 6. Beispiel: Raw SSE

Modus A, Workspace-Modell, `stream:true` (gekürzt):

```
data: {"id": "chatcmpl-mock", "object": "chat.completion.chunk", "created": 1797164214, "model": "mock-gpt", "choices": [{"index": 0, "delta": {"content": "**Hallo!** D"}, "finish_reason": null}]}

data: {"id": "chatcmpl-mock", "object": "chat.completion.chunk", "created": 1797164214, "model": "mock-gpt", "choices": [{"index": 0, "delta": {"content": "\n![x](https:"}, "finish_reason": null}]}

data: {"id": "chatcmpl-mock", "object": "chat.completion.chunk", "created": 1797164238, "model": "mock-gpt", "choices": [{"index": 0, "delta": {}, "finish_reason": "stop"}], "usage": {"prompt_tokens": 10, "completion_tokens": 20, "total_tokens": 30}}

data: [DONE]
```

Header: `content-type: text/event-stream`, `transfer-encoding: chunked`. Im Feld `model` steht das **Basis-Modell** (`mock-gpt`), nicht das Workspace-Modell.

Modus A mit `features.web_search` + `params.function_calling:"legacy"`: zuerst ein Nicht-OpenAI-Event:

```
data: {"sources":[{"source":{"docs":[{"content":"Heute sonnig, 12 Grad.","metadata":{"source":"https://example.org/wetter","title":"Wetter Berlin","link":"https://example.org/wetter"}}],"name":"wetter berlin","type":"web_search","urls":["https://example.org/wetter","https://example.org/news"],"queries":["wetter berlin"]},"document":["Heute sonnig, 12 Grad.", "..."],"metadata":[...],"citation_ids":[1,2]}]}

data: {"id": "chatcmpl-mock", "object": "chat.completion.chunk", ... "delta": {"content": "..."} ...}
```

Modus A' (`session_id` gesetzt, native): Builtin-Tool-Call kommt roh beim Client an:

```
data: {"choices": [{"index": 0, "delta": {"role": "assistant", "tool_calls": [{"index": 0, "id": "call_1", "type": "function", "function": {"name": "search_web", "arguments": "{\"query\": \"wetter berlin\"}"}}]}, "finish_reason": null}], ...}

data: {"choices": [{"index": 0, "delta": {}, "finish_reason": "tool_calls"}], ...}

data: [DONE]
```

---

## 7. Offene Risiken / Überraschungen

1. **`stream:true` mit `chat_id`+`id` liefert HTTP-Body `null`** (`application/json`, 200). Die Inhalte gehen nur in DB/Socket. Wer im Gerät „Streaming + Historie“ erwartet, landet hier in einer Sackgasse.
2. **Die `chat_id` fehlt bei neuen Server-Chats** (Modus B, `parent_id:null`) in der synchronen Antwort. Workaround: vorher `POST /api/v1/chats/new`.
3. **Socket.IO akzeptiert keine API-Keys.** Für Echtzeit-Events bräuchte das Gerät Benutzername/Passwort (signin → JWT, läuft per Default nach 4 Wochen ab, Erneuerung nötig) oder einen eigenen Proxy (Hub), der die Socket-Seite übernimmt.
4. **Native Function Calling ist Default.** Ohne `session_id` werden Builtin-Tools nicht injiziert, mit `session_id` und ohne `chat_id` werden sie injiziert, aber nicht ausgeführt. Das Gerät darf `session_id` also nie „zum Spaß“ setzen.
5. **Nicht-OpenAI-Events im SSE** (`{"sources":…}` ohne `choices`). Der SSE-Parser auf dem ESP32 muss unbekannte JSON-Objekte tolerieren.
6. **Unbekannte Pfade liefern die SPA-HTML mit 200** (z. B. `/api/v1/models/`, `/api/v1/foo`). Das Gerät muss `content-type` prüfen und nicht nur den Statuscode.
7. **TTS-Content-Type ist immer `audio/mpeg`**, egal welches `response_format`. Die Modell-Stimme wird nicht automatisch angewendet.
8. **STT verlangt korrekten Part-Content-Type und eine passende Endung.** `.opus` wird abgelehnt, `.ogg` geht. Server braucht ffmpeg.
9. **Bilder** (generiert oder hochgeladen) sind nur mit Auth abrufbar (`/api/v1/files/{id}/content`). Das Gerät muss den Key mitschicken, und das PNG muss auf dem ESP32 dekodiert/skaliert werden (Größe!).
10. **API-Key-Rechte:** Nicht-Admins brauchen `features.api_keys` (Default aus), dazu `chat.stt`/`chat.tts` (Default an). Ein Admin-Key auf dem Gerät wäre ein Sicherheitsrisiko (z. B. `/api/v1/audio/config` gibt Upstream-Keys preis).
11. **Version 0.14.0 ist stark umgebaut** (Responses-Format intern, `output[]`, Runs, Tether, Machines). Ältere Doku/Community-Beispiele (z. B. `ENABLE_API_KEY`, `/api/v1/models/` als Liste) passen nicht mehr. Die Matrix gilt für 0.14.0 und muss bei Updates neu geprüft werden.
12. Nicht geprüft: echte LLM-Provider (Tool-Call-Formate, Reasoning-Tags), Vision-Upload im Chat (`files` in `user_message`), Verhalten mit Redis/mehreren Workern, Rate-Limits, Inhalte der Websuche in nativen Quellen (Feld `sources` blieb in Modus C leer).

---

## 8. Reproduktion

```bash
SP=/tmp/spike   # beliebiges Arbeitsverzeichnis
mkdir -p $SP && cd $SP
uv venv --python 3.11 venv && VIRTUAL_ENV=$PWD/venv uv pip install open-webui   # -> 0.14.0

# Mock (OpenAI-kompatibel, Port 9100): /v1/models, /v1/chat/completions (SSE+JSON, Markdown+Bild,
# Tool-Call bei "TOOLTEST"), /v1/audio/transcriptions -> {"text":"Hallo Welt"}, /v1/audio/speech -> audio/mpeg,
# /v1/images/generations -> b64 PNG, /search -> SearXNG-JSON
python3 mock.py &

export DATA_DIR=$SP/data WEBUI_AUTH=True ENABLE_API_KEYS=True WEBUI_SECRET_KEY=spike-secret \
  OPENAI_API_BASE_URL=http://127.0.0.1:9100/v1 OPENAI_API_KEY=x ENABLE_OLLAMA_API=False \
  AUDIO_STT_ENGINE=openai AUDIO_STT_OPENAI_API_BASE_URL=http://127.0.0.1:9100/v1 AUDIO_STT_OPENAI_API_KEY=x AUDIO_STT_MODEL=whisper-1 \
  AUDIO_TTS_ENGINE=openai AUDIO_TTS_OPENAI_API_BASE_URL=http://127.0.0.1:9100/v1 AUDIO_TTS_OPENAI_API_KEY=x \
  HF_HUB_OFFLINE=1 OFFLINE_MODE=true RAG_EMBEDDING_MODEL_AUTO_UPDATE=False BYPASS_EMBEDDING_AND_RETRIEVAL=True \
  ENABLE_PERSISTENT_CONFIG=False ENABLE_WEB_SEARCH=True WEB_SEARCH_ENGINE=searxng SEARXNG_QUERY_URL=http://127.0.0.1:9100/search \
  BYPASS_WEB_SEARCH_WEB_LOADER=True BYPASS_WEB_SEARCH_EMBEDDING_AND_RETRIEVAL=True \
  ENABLE_IMAGE_GENERATION=True IMAGE_GENERATION_ENGINE=openai IMAGES_OPENAI_API_BASE_URL=http://127.0.0.1:9100/v1 IMAGES_OPENAI_API_KEY=x IMAGE_GENERATION_MODEL=dall-e-3
venv/bin/open-webui serve --port 8080 &
until curl -sf localhost:8080/health; do sleep 3; done
# (Fehler "Error loading SentenceTransformer" im Log ist offline erwartet und harmlos)

B=http://localhost:8080
TOK=$(curl -s -X POST $B/api/v1/auths/signup -H 'Content-Type: application/json' \
  -d '{"name":"Admin","email":"admin@example.com","password":"Sp1ke-Passw0rd!"}' | jq -r .token)
K=$(curl -s -X POST $B/api/v1/auths/api_key -H "Authorization: Bearer $TOK" | jq -r .api_key)
H=(-H "Authorization: Bearer $K" -H 'Content-Type: application/json')

curl -s $B/api/version; curl -s $B/api/models -H "Authorization: Bearer $K"
curl -s $B/api/v1/models/create "${H[@]}" -d '{"id":"ink-assistant","base_model_id":"mock-gpt","name":"Ink Assistant","meta":{"description":"Sprachassistent","capabilities":{"web_search":true,"image_generation":true,"citations":true},"voice":{"voice":"nova"}},"params":{"system":"Du bist ein knapper Sprachassistent."}}'

# Modus A
curl -sN $B/api/chat/completions "${H[@]}" -d '{"model":"ink-assistant","stream":true,"messages":[{"role":"user","content":"Hallo"}]}'
# Websuche inline (legacy)
curl -sN $B/api/chat/completions "${H[@]}" -d '{"model":"ink-assistant","stream":true,"features":{"web_search":true},"params":{"function_calling":"legacy"},"messages":[{"role":"user","content":"Wetter Berlin?"}]}'
# Modus B (empfohlen): Chat anlegen, dann synchron
CID=$(curl -s $B/api/v1/chats/new "${H[@]}" -d '{"chat":{"title":"Geraet","models":["ink-assistant"],"history":{"messages":{},"currentId":null},"messages":[]}}' | jq -r .id)
curl -s $B/api/chat/completions "${H[@]}" -d '{"model":"ink-assistant","stream":false,"chat_id":"'$CID'","parent_id":null,"id":"a1","user_message":{"id":"u1","role":"user","content":"Erste Frage","parentId":null,"childrenIds":[],"timestamp":0},"messages":[{"role":"user","content":"Erste Frage"}],"background_tasks":{"title_generation":true,"follow_up_generation":true}}'
curl -s $B/api/v1/chats/$CID -H "Authorization: Bearer $K"
# Modus C (async)
curl -s $B/api/chat/completions "${H[@]}" -d '{"model":"ink-assistant","stream":true,"session_id":"device-1","chat_id":"'$CID'","parent_id":"a1","id":"a2","user_message":{"id":"u2","role":"user","content":"TOOLTEST Wetter?","parentId":"a1","childrenIds":[],"timestamp":0},"messages":[{"role":"user","content":"TOOLTEST Wetter?"}]}'
curl -s $B/api/v1/chats/$CID/runs -H "Authorization: Bearer $K"

# Audio
ffmpeg -f lavfi -i "sine=frequency=440:duration=2" -ar 16000 -ac 1 test.wav
ffmpeg -i test.wav -c:a libopus -b:a 24k test.ogg
curl -s $B/api/v1/audio/transcriptions -H "Authorization: Bearer $K" -F "file=@test.wav;type=audio/wav" -F language=de
curl -s $B/api/v1/audio/transcriptions -H "Authorization: Bearer $K" -F "file=@test.ogg;type=audio/ogg" -F language=de
curl -s -D - -o tts.mp3 $B/api/v1/audio/speech "${H[@]}" -d '{"input":"Hallo Welt","voice":"nova","model":"tts-1"}'
curl -s $B/api/v1/audio/voices -H "Authorization: Bearer $K"

# Bilder
curl -s $B/api/v1/images/generations "${H[@]}" -d '{"prompt":"Ein Apfel"}'
curl -s -o img.png $B/api/v1/files/<id>/content -H "Authorization: Bearer $K"
```

Relevante Quellstellen (0.14.0, `site-packages/open_webui/`): `main.py` (`chat_completion`, `get_app_config`, Runs-Endpoints), `utils/middleware.py` (`process_chat_payload`: `use_builtin_tools` hängt an `session_id`; `streaming_chat_response_handler`; `chat_image_generation_handler`; `get_event_emitter_and_caller`), `utils/auth.py` (`get_current_user_by_api_key`, `get_human_user`, `get_verified_user_by_token` für Socket), `socket/main.py` (`connect`, `user-join`), `routers/audio/__init__.py`, `config.py` (Env-Namen).

## 9. Entscheidung für die Firmware (Abwägung Geschwindigkeit ↔ Funktionsumfang)

Der Basis-Flow aus 3.1 liefert keine Token-Streams; das widerspricht dem obersten UX-Ziel (erstes Wort nach < 2,5 s). Deshalb drei Pfade, die das Gerät automatisch wählt:

| Pfad | Wann | Wie | Ergebnis |
|---|---|---|---|
| **Schnell** (Standard) | Assistent ohne Server-Tools; Websuche optional | Modus A mit `stream:true`, Verlauf schickt das Gerät selbst mit; Websuche über `params.function_calling:"legacy"` (Quellen kommen als erstes SSE-Ereignis). Nach dem Stream schreibt das Gerät den Durchlauf in den OpenWebUI-Chat (`/api/v1/chats/new` bzw. `/api/v1/chats/{id}`) und holt Antwortvorschläge über `/api/v1/system_model/follow_up/completions` – parallel zur Sprachausgabe. | Token-Streaming + satzweise TTS, Chat erscheint in der Web-UI, Folgefragen |
| **Voll** (über Hub) | Assistent nutzt Server-Tools/Bildgenerierung und der `owui-ink-hub` läuft | Hub-Relay: der Hub hält die Socket.IO-Verbindung mit Login-Token, startet Modus C und streamt Text/Status/Bilder an das Gerät weiter | Volle Parität **mit** Streaming |
| **Voll** (ohne Hub) | wie oben, kein Hub | Modus B/C mit Polling auf `/api/v1/chats/{id}/runs` | Volle Parität, aber Antwort erscheint erst am Ende (Statusanzeige „Tool läuft …“) |

Noch zu prüfen (Phase 1, Testbed): ob `POST /api/v1/chats/{id}` mit API-Key Nachrichten-Bäume so schreibt, dass Titel und Verlauf in der Web-UI korrekt erscheinen; Zitate im Async-Modus.

Konsequenzen für die Firmware: STT-Upload als `audio/ogg` mit Dateiendung `.ogg` (nicht `.opus`); Stimme immer selbst mitsenden; Content-Type jeder Antwort prüfen (unbekannte Pfade liefern HTML mit 200); Modell-Liste über `/api/models`.


## Umsetzung ab 0.6.0: Modus C mit Polling

Das Gerät nutzt Modus C (wie die Weboberfläche), damit alle Einstellungen am Modell greifen: natives Function
Calling, MCP-Server, eigene Tools, Filter (`filterIds`), Standard-Features (`defaultFeatureIds`) und Wissen.

1. `POST /api/chat/completions` mit `model`, `id` (ID der Antwort), `session_id` (`owui-ink-<uuid>`),
   `parent_id` (`null` = neuer Chat, sonst ID der letzten Antwort) und bei Fortsetzung `chat_id`, dazu
   `user_message`, `messages`, `tool_ids`, `features`, `background_tasks`. Antwort:
   `{"status":true,"run_ids":[…],"chat_id":"…"}`.
2. `GET /api/v1/chats/{chat_id}` alle 400 ms (Datensparmodus 1 s): `chat.history.messages[id]` liefert `content`,
   `done`, `output[]` (`function_call` ohne passendes `function_call_output` = Werkzeug läuft), `sources`, `error`
   und kurz nach `done` die `followUps`. Nach `done` wird höchstens 15 s auf Vorschläge gewartet.
3. Stopp: `POST /api/v1/chats/{chat_id}/runs/cancel`.

Socket.IO braucht ein JWT; mit API-Key bleibt nur das Polling. Antwortet eine ältere Instanz mit SSE statt mit dem
Start-JSON, fällt das Gerät auf den bisherigen Ablauf zurück (Legacy-Werkzeuge, Gerät speichert den Chat selbst).
Geprüft gegen OpenWebUI 0.14.0.

## Mitteilungen (ab 0.20.0)

Der Hub (`hub/app/inbox.py`) liest mit dem API-Schlüssel. Alles geht mit API-Key, Socket.IO ist nicht nötig. Zeiten liefert OpenWebUI in Nanosekunden.

| OpenWebUI-Endpunkt | Wofür |
|---|---|
| `GET /api/v1/auths/` | eigene Nutzer-ID (eigene Kanalnachrichten auslassen) |
| `GET /api/v1/automations/list` | `last_run` je Automation (`id`, `chat_id`, `status`, `output`, `created_at`); `chat_id` `channel:<id>` = Lauf schrieb in einen Kanal |
| `GET /api/v1/chats/{id}` | letzte Antwort eines Laufs als Text |
| `GET /api/v1/channels/` | Kanalliste für die Auswahl im Hub |
| `GET /api/v1/channels/{id}/messages?limit=` | neue Nachrichten seit dem letzten Stand |
| `POST /api/v1/channels/{id}/messages/post` | Antwort vom Gerät, `parent_id` = Thread |
| `GET /api/v1/notifications/inbox?limit=` | Posteingang (404, wenn Benachrichtigungen aus sind) |
| `PATCH /api/v1/notifications/inbox/{id}` | gelesen |

Hub-Endpunkte:
- **Gerät** (mit `X-OWUI-Ink: 1`):
  - `GET /api/device/inbox?since=<rev>` liefert `{rev, unread, quiet, items}` oder 304
  - `POST /api/device/inbox/{id}/read`
  - `POST /api/device/inbox/{id}/reply {text}` (nur Kanal-Einträge, sonst 409)
- **Hub-Seite:**
  - `GET /api/inbox`
  - `PUT /api/inbox/settings`
  - `POST /api/inbox/poll`
  - `DELETE /api/inbox`

