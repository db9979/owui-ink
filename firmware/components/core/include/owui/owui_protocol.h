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
};
// GET /api/models → Liste (Assistenten zuerst, danach Basismodelle, jeweils nach Name).
std::vector<ModelInfo> ParseModels(std::string_view json);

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

// GET /api/v1/chats/?page=N → Liste (neueste zuerst)
struct ChatSummary {
    std::string id, title;
    int64_t updated_at = 0;  // Unix-Sekunden
};
std::vector<ChatSummary> ParseChatList(std::string_view json);

// GET /api/v1/chats/{id} → aktueller Zweig (Wurzel → currentId), nur Nutzer- und Assistenten-Nachrichten
struct LoadedMessage {
    std::string id, role, content;  // content unverändert (kann <details>-Blöcke enthalten)
};
struct LoadedChat {
    std::string id, title, model;
    std::vector<LoadedMessage> path;
};
std::optional<LoadedChat> ParseChat(std::string_view json);

// Antwort von /api/v1/chats/new → chat_id.
std::optional<std::string> ParseChatId(std::string_view json);

// OpenWebUI liefert für unbekannte Pfade die Web-App (HTML) mit Status 200.
// Vor jedem JSON-Parse prüfen.
bool IsJsonContentType(std::string_view content_type);

}  // namespace owui
