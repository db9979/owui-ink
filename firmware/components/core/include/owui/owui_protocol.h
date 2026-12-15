// SPDX-License-Identifier: MIT
// OpenWebUI-Protokoll ohne Transport: baut Request-Bodies und dekodiert Antworten.
// Der Transport (esp_http_client auf dem Gerät, fetch im virtuellen Gerät) liegt in der Plattform.
// Grundlage: docs/api-compat.md (geprüft gegen OpenWebUI 0.14.0), Abschnitt 9 „Schnell-Pfad“.
#pragma once
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace owui {

struct ChatMessage {
    std::string role;     // "system" | "user" | "assistant"
    std::string content;
};

struct ChatRequestOptions {
    std::string model;
    std::vector<ChatMessage> messages;  // Verlauf inkl. neuer Frage (Schnell-Pfad schickt ihn selbst)
    bool stream = true;
    bool web_search = false;
    std::vector<std::string> tool_ids;  // Werkzeuge des Assistenten (info.meta.toolIds)
    bool voice_optimized = false;       // knappe, vorlesbare Antworten
    std::string language = "de";        // für den Sprach-Hinweis
};

// Body für POST /api/chat/completions (Modus A, direkt).
std::string BuildChatRequest(const ChatRequestOptions& opt);

// Body für POST /api/v1/audio/speech.
std::string BuildSpeechRequest(std::string_view text, std::string_view voice);

// Body für POST /api/v1/system_model/follow_up/completions.
std::string BuildFollowUpRequest(std::string_view model, const std::vector<ChatMessage>& messages);

struct Source {
    std::string title;
    std::string url;
};

// Dekodiert die data:-Zeilen eines /api/chat/completions-SSE-Streams.
class ChatStreamDecoder {
public:
    std::function<void(std::string_view delta)> on_delta;
    std::function<void(const std::vector<Source>&)> on_sources;
    std::function<void(std::string_view finish_reason)> on_done;
    std::function<void(std::string_view message)> on_error;

    // Eine data:-Zeile (ohne "data: "). Gibt false bei nicht lesbarem JSON zurück.
    bool HandleData(std::string_view data);
    bool done() const { return done_; }
    void Reset() { done_ = false; }

private:
    bool done_ = false;
};

// Nicht-Stream-Antwort (OpenAI-JSON) → Text; std::nullopt bei Fehler.
std::optional<std::string> ParseCompletionText(std::string_view json, std::string* error = nullptr);

struct ModelInfo {
    std::string id;
    std::string name;
    std::string description;
    std::string voice;      // info.meta.voice.voice (TTS-Stimme des Assistenten)
    bool is_assistant = false;  // Workspace-Modell (preset / base_model_id)
    std::vector<std::string> tool_ids;  // info.meta.toolIds – müssen bei API-Aufrufen mitgeschickt werden
    std::vector<std::string> default_features;  // info.meta.defaultFeatureIds (z. B. web_search, code_interpreter)
    bool vision = true;  // info.meta.capabilities.vision (fehlt die Angabe: OpenWebUI erlaubt Bilder)
};
// GET /api/models → Liste (Assistenten zuerst, danach Basismodelle, jeweils nach Name).
std::vector<ModelInfo> ParseModels(std::string_view json);

// ---- Nativer Ablauf (wie die Weboberfläche von OpenWebUI 0.14) ----
// Die Instanz legt Chat und Nachrichten selbst an, führt Werkzeuge, MCP-Server, Filter und eingebaute
// Werkzeuge serverseitig aus und erzeugt Titel und Antwortvorschläge. Das Gerät liest die Antwort live mit
// (GET /api/v1/chats/{id}).
struct NativeTurn {
    std::string model;
    std::string chat_id;        // leer = neuer Chat
    std::string parent_id;      // letzte Nachricht des Zweigs (leer bei neuem Chat)
    std::string user_id, assistant_id, session_id;
    std::string content;
    std::vector<std::string> tool_ids;
    std::vector<std::string> features;  // eingeschaltete Funktionen (web_search, code_interpreter, …)
    int64_t timestamp = 0;
    std::string image;          // Foto als data:-URL (JPEG) – geht als Bild mit der Frage an das Modell
};
std::string BuildNativeChatRequest(const NativeTurn& t);

// Antwort auf den Start: {"status":true,"run_ids":[…],"chat_id":"…"} → chat_id
std::optional<std::string> ParseNativeStart(std::string_view json);

// Stand einer Antwort im Chat (GET /api/v1/chats/{id})
// Bild aus einer HTML-Einbettung eines Werkzeugs (OpenWebUI „embeds“, z. B. eine Bildergalerie)
struct EmbedImage {
    std::string src;  // data:-URI, absolute oder Instanz-relative URL
    std::string alt;  // Bildunterschrift
    bool operator==(const EmbedImage& o) const { return src == o.src && alt == o.alt; }
};
// <img src=… alt=…> aus HTML ziehen (höchstens max Bilder, ohne leere/Platzhalter-Bilder).
std::vector<EmbedImage> ExtractHtmlImages(std::string_view html, size_t max = 8);

struct LiveMessage {
    bool found = false;
    bool done = false;
    std::string content;            // unverändert (kann <details>-Blöcke enthalten)
    std::string tool_running;       // Name des Werkzeugs, das gerade läuft
    std::vector<std::string> follow_ups;
    std::vector<Source> sources;
    std::string error;
    std::string title;              // Titel des Chats
    std::vector<EmbedImage> embed_images;  // aus embeds der Nachricht bzw. der Werkzeugergebnisse
    std::string status;             // letzte Statusmeldung (statusHistory), z. B. „Kiwix: suche …“
    bool status_done = true;        // Schritt abgeschlossen
};
LiveMessage ParseLiveMessage(std::string_view chat_json, std::string_view message_id);
// Feste englische Statustexte von OpenWebUI übersetzen (eigene Werkzeug-Texte bleiben, wie sie sind)
std::string LocalizeStatus(const std::string& text, bool german);

// POST /api/v1/audio/transcriptions → Text.
std::optional<std::string> ParseTranscription(std::string_view json);

// Antwort des Follow-up-Endpunkts → Vorschläge (max. `limit`).
std::vector<std::string> ParseFollowUps(std::string_view json, size_t limit = 3);

// Ein abgeschlossener Durchlauf für die Speicherung im OpenWebUI-Verlauf.
struct ChatTurn {
    std::string user_id, user_content;
    std::string assistant_id, assistant_content;
    int64_t timestamp = 0;  // Unix-Sekunden
};
// Body für POST /api/v1/chats/new bzw. /api/v1/chats/{id}: vollständiger Verlauf als Baum.
std::string BuildChatSave(std::string_view title, std::string_view model, const std::vector<ChatTurn>& turns);
// Nur neue Nachrichten an einen bestehenden Chat anhängen (parent_id = letzte Nachricht des Zweigs).
// OpenWebUI führt den Verlauf zusammen; Zweige und Werkzeug-Ergebnisse aus der Weboberfläche bleiben erhalten.
std::string BuildChatExtend(std::string_view parent_id, std::string_view model, const std::vector<ChatTurn>& turns);

// GET /api/v1/chats/?page=N, /chats/pinned, /chats/search?text=… → Liste (neueste zuerst)
struct ChatSummary {
    std::string id, title;
    int64_t updated_at = 0;  // Unix-Sekunden
    bool pinned = false;
};
std::vector<ChatSummary> ParseChatList(std::string_view json);
// OpenWebUI-Notizen (/api/v1/notes): Liste (/?page=, /pinned, /search → {items}) und einzelne Notiz (/{id})
struct NoteSummary {
    std::string id, title, md;  // md: in Listen gekürzt, bei /{id} vollständig
    int64_t updated_at = 0;     // Unix-Sekunden (OpenWebUI liefert Nanosekunden)
    bool pinned = false;
};
std::vector<NoteSummary> ParseNoteList(std::string_view json);
std::optional<NoteSummary> ParseNote(std::string_view json);
// Body für /notes/create und /notes/{id}/update: {title, data:{content:{md, html}}}
std::string BuildNoteSave(std::string_view title, std::string_view md);
// Titel aus dem Text: erste Zeile ohne Markdown-Zeichen, höchstens 60 Zeichen
std::string NoteTitleFrom(std::string_view md);
// Warteschlange im Speicher: dieselbe Form wie die Liste (ParseNoteList liest sie zurück)
std::string SerializeNotes(const std::vector<NoteSummary>& notes);

// ---- vom Hub (nicht OpenWebUI) ----
// GET {hub}/api/device/photo → {"id":…, "image":"data:image/jpeg;base64,…", "preview":"data:image/png;base64,…"}
struct HubPhoto {
    std::string id, image, preview;
};
std::optional<HubPhoto> ParseHubPhoto(std::string_view json);
// GET {hub}/api/books → {"books":[{"id","title","author","folder","chapters":["…",…]}],"folders":["Romane",…]}
struct BookInfo {
    std::string id, title, author;
    std::string folder;                 // „Romane/Krimis“, leer = oberste Ebene
    std::vector<std::string> chapters;  // Kapitelüberschriften
    std::string mode = "text";          // PDF: „text“, „seiten“ (Seitenbilder) oder „quer“ (halbe Seiten, gedreht)
    bool PageView() const { return mode == "seiten" || mode == "quer"; }
};
std::vector<BookInfo> ParseBookList(std::string_view json);

// Mitteilungen über den Hub: GET {hub}/api/device/inbox?since=<rev> → {"rev","unread","quiet","items":[…]}
// (304 ohne Änderung). kind: „automation“ (z. B. Morgen-Briefing, chat_id), „channel“ (Kanalnachricht,
// beantwortbar), „inbox“ (Posteingang von OpenWebUI). Siehe hub/app/inbox.py.
struct InboxItem {
    std::string id, kind, title, text, from, chat_id, channel_id;
    int64_t at = 0;  // Unix-Sekunden
    bool read = false;
    bool CanReply() const { return !channel_id.empty(); }
};
struct InboxFeed {
    int64_t rev = -1;
    int unread = 0;
    bool quiet = false;  // Nachtruhe laut Hub: keine Hinweise
    std::vector<InboxItem> items;  // neueste zuerst
};
std::optional<InboxFeed> ParseInbox(std::string_view json);
std::vector<std::string> ParseBookFolders(std::string_view json);  // auch leere, im Hub angelegte Ordner

// Eine Ebene der Bibliothek: direkte Unterordner von `dir` (mit Zahl der Bücher darin, auch tiefer) und die
// Bücher genau in `dir`. Ordner ohne Buch und ohne Unterordner mit Buch werden am Gerät nicht gezeigt.
struct LibraryLevel {
    struct Folder { std::string path, name; int books = 0; };
    std::vector<Folder> folders;   // alphabetisch
    std::vector<size_t> books;     // Indizes in die Bücherliste, Reihenfolge wie geliefert
};
LibraryLevel ListLibrary(const std::vector<BookInfo>& books, const std::vector<std::string>& folders,
                         std::string_view dir);
std::string ParentFolder(std::string_view dir);  // „a/b“ → „a“, „a“ → „“

// Für Suchanfragen in der URL (RFC 3986, UTF-8 bleibt als %XX)
std::string UrlEncode(std::string_view s);

// GET /api/v1/chats/{id} → aktueller Zweig (Wurzel → currentId), nur Nutzer- und Assistenten-Nachrichten
struct LoadedMessage {
    std::string id, role, content;  // content unverändert (kann <details>-Blöcke enthalten)
    std::vector<EmbedImage> embed_images;
    bool done = true;  // Assistent: false, solange OpenWebUI die Antwort noch schreibt
    // Zweige: Geschwister mit demselben Vorgänger (z. B. neu erzeugte Antworten), in OpenWebUI-Reihenfolge
    std::vector<std::string> siblings;  // leer = keine Alternativen
    int branch = 0;                     // Position dieser Nachricht in siblings
};
struct LoadedChat {
    std::string id, title, model;
    std::vector<LoadedMessage> path;
};
// via: statt des aktuellen Zweigs (currentId) den Zweig über diese Nachricht, bis zur neuesten Antwort darunter
std::optional<LoadedChat> ParseChat(std::string_view json, std::string_view via = {});

// Antwort von /api/v1/chats/new → chat_id.
std::optional<std::string> ParseChatId(std::string_view json);

// OpenWebUI liefert für unbekannte Pfade die Web-App (HTML) mit Status 200.
// Vor jedem JSON-Parse prüfen.
bool IsJsonContentType(std::string_view content_type);

}  // namespace owui
