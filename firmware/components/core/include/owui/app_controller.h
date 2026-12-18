// SPDX-License-Identifier: MIT
// Herz der App: verbindet Gesprächsablauf, OpenWebUI-Protokoll, Satz-TTS und Netzregeln.
// Die Oberfläche liest nur den Zustand (Getter) und ruft die Aktionen; on_change meldet, was neu ist.
#pragma once
#include <cstdint>
#include <deque>
#include <memory>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "owui/conversation_fsm.h"
#include "owui/i18n.h"
#include "owui/image_pipeline.h"
#include "owui/net_policy.h"
#include "owui/offline_cache.h"
#include "owui/reminders.h"
#include "owui/owui_protocol.h"
#include "owui/platform.h"
#include "owui/sentence_splitter.h"
#include "owui/sse_parser.h"
#include "owui/word_suggest.h"
#include "owui/quick_actions.h"
#include "owui/stream_filter.h"
#include "owui/workshop.h"

namespace owui {

struct AppConfig {
    std::string url_primary;        // z. B. http://owui.lan:8080
    std::string url_secondary;      // öffentlich, für unterwegs (optional)
    std::string api_key;
    std::string hub_url;            // owui-ink-hub (Bücher, Foto vom Handy); leer = ohne Hub
    std::string hub_auth;           // Authorization-Header für den Hub (z. B. Basic …), leer = keiner
    std::string model;              // leer = erster Assistent
    std::string voice;              // leer = Stimme des Assistenten
    UiLang lang = UiLang::De;
    bool speech = true;             // Antworten vorlesen
    bool web_search = false;
    bool voice_optimized = true;
    // Nativer Ablauf wie die Weboberfläche: OpenWebUI verwaltet den Chat und führt Werkzeuge, MCP-Server,
    // Filter und eingebaute Werkzeuge selbst aus. false = älterer Weg (Stream direkt, Gerät speichert).
    bool native = true;
    // Laufende Antwort über den Hub mitlesen (eine Verbindung statt Abfrage alle 400 ms); fällt bei
    // Problemen von selbst auf die direkte Abfrage zurück.
    bool hub_relay = true;
    NetMode net_mode = NetMode::Auto;
    DataSaver data_saver = DataSaver::Auto;
    // Nach dem Loslassen noch kurz weiter aufnehmen, damit die letzte Silbe nicht abgeschnitten wird
    int stt_tail_ms = 300;
};

struct UiMessage {
    std::string id;
    std::string role;  // "user" | "assistant"
    std::string text;
    std::vector<Source> sources;
    bool streaming = false;
    bool interrupted = false;
    std::string sent;  // tatsächlich gesendeter Text, falls er von text abweicht (z. B. Meeting-Transkript)
    struct Image { std::string key, alt; };
    std::vector<Image> images;  // Bilder aus Werkzeug-Einbettungen (Galerie), stehen über dem Text
    std::vector<std::string> siblings;  // Zweige aus OpenWebUI (z. B. neu erzeugte Antworten); leer = keine
    int branch = 0;                     // Position in siblings
};

// Meeting-Aufnahme: Abschnitte werden laufend transkribiert, ohne Netz später nachgereicht
struct MeetingSegment {
    int64_t offset_ms = 0;  // Beginn ab Start der Aufnahme
    std::string wav;        // bis zur Transkription
    std::string text;
    enum class State { Queued, Sending, Done } state = State::Queued;
};
struct MeetingState {
    bool active = false;    // Aufnahme läuft oder pausiert
    bool paused = false;
    bool finished = false;  // beendet, wartet auf Zusammenfassung/Verwerfen
    bool storage_full = false;
    int64_t started_unix = 0;
    int64_t elapsed_ms = 0;
    std::vector<MeetingSegment> segments;
    size_t done() const { size_t n = 0; for (auto& s : segments) n += s.state == MeetingSegment::State::Done; return n; }
    size_t waiting() const { return segments.size() - done(); }
    bool any() const { return active || finished; }
};

struct AppError {
    StrId id;
    std::string detail;
    bool fatal = true;  // false: Hinweis, Gespräch läuft weiter (z. B. TTS fehlt)
};

// Ein Bild aus einer Antwort (Schlüssel: URL wie im Markdown)
struct ImageSlot {
    enum class State { Loading, Ready, Failed, Deferred };
    State state = State::Loading;
    GrayImage img;               // verkleinert auf höchstens kImageMaxW × kImageMaxH, noch nicht gedithert
    ImageError error = ImageError::None;
    uint32_t req = 0;
    int64_t used = 0;
    bool queued = false;
    bool user_requested = false;  // angetippt: auch im Datensparmodus volle Größe
    bool pinned = false;          // aus einer Einbettung dekodiert: nicht verdrängen (kein Neuladen möglich)
};
constexpr int kImageMaxW = 684, kImageMaxH = 1216;
constexpr int64_t kMeetingSegmentMs = 30000;  // Abschnittslänge: kurze Wartezeit auf Text, wenig Verlust bei Abbruch

enum Dirty : uint32_t {
    kDirtyState = 1, kDirtyMessages = 2, kDirtyFollowUps = 4, kDirtyModels = 8,
    kDirtyError = 16, kDirtyNet = 32, kDirtyChats = 64, kDirtyQuick = 128, kDirtyImages = 256, kDirtyMeeting = 512,
    kDirtyDictation = 1024,  // Diktat fertig: Text liegt für die Tastatur bereit
    kDirtyNotes = 2048,      // Notizen-Liste oder offene Notiz geändert
    kDirtyNotice = 4096,     // kurze Meldung für die UI (TakeNotice), z. B. „Notiz gespeichert“
    kDirtyPhoto = 8192,      // Foto vom Handy angekommen oder verworfen
    kDirtyBooks = 16384,     // Bücherliste oder Kapitel geladen
    kDirtyWorkshop = 32768,  // Werkstatt: Liste, offene Aufgabe oder Verfügbarkeit geändert
    kDirtyInbox = 65536,     // Mitteilungen geändert (neue, gelesen)
    kDirtyReminders = 131072,  // Erinnerungen geändert oder eine fällig (due_reminder)
    kDirtyLookup = 262144,     // Wörterbuch: Ergebnis da
    kDirtyAudiobook = 524288,  // Hörbuch: Satz, Kapitel oder Timer geändert
    kDirtyDiag = 1048576,      // Audio-Test oder Rahmentasten-Messung geändert
};

class AppController {
public:
    AppController(Platform& p, AppConfig cfg);
    ~AppController();

    std::function<void(uint32_t dirty)> on_change;

    // Aktionen
    void Start();                         // Modelle laden
    void SubmitText(std::string text);    // Tastatur / Antwortvorschlag
    // Verbindungen zu OpenWebUI (und Hub) vorab aufbauen; z. B. beim Öffnen der Tastatur
    void WarmUp();
    void PttDown(bool dictate = false);   // Sprechtaste (unterbricht laufende Antwort); dictate: Text nur ins Textfeld
    bool dictating() const { return dictate_; }
    std::string TakeDictation() { std::string t; t.swap(dictation_); return t; }
    void PttUp();
    // Freihändig fragen (Aktivierungswort, Taste einer BT-Fernbedienung): Aufnahme startet sofort und
    // endet von selbst nach einer Sprechpause; ohne Sprache wird nach einigen Sekunden abgebrochen.
    void HandsFree();
    bool hands_free() const { return hf_active_; }
    bool stt_tail_pending() const { return stt_tail_due_ >= 0; }
    void Cancel();                        // HOME
    // Text vorlesen, ohne zu fragen (Lesemodus „Vorlesen ab hier“); Cancel() beendet es
    void ReadAloud(std::string_view text);
    bool reading_aloud() const;
    void NewChat();
    void SelectModel(const std::string& id);
    // Standard-Assistent (z. B. aus dem Hub): gilt sofort, wenn noch kein Gespräch läuft, sonst ab dem
    // nächsten neuen Chat; bleibt über Neustarts gespeichert.
    void SetDefaultModel(const std::string& id);
    void ChooseFollowUp(size_t index);
    void SetLinkState(const LinkState& s);
    void SetNetMode(NetMode m);
    void SetDataSaver(DataSaver d);
    void SetSpeech(bool on);
    void SetWebSearch(bool on);
    void SetLanguage(UiLang lang);        // Oberfläche + Spracherkennung + Antwortsprache
    Platform& platform() { return p_; }   // UI steuert darüber Licht, Lautstärke, Standby
    void DismissError();
    void Retry();                         // letzte Frage nach einem Fehler erneut senden
    // Verlauf aus OpenWebUI
    void LoadChats(bool more = false, bool quiet = false);  // erste bzw. nächste Seite (angepinnte zuerst); quiet: Fehler nicht melden
    void SearchChats(std::string query);  // Titel und Inhalt durchsuchen; leer = normale Liste
    const std::string& chat_query() const { return chat_query_; }
    void TogglePinChat(const std::string& id);
    void DeleteChat(const std::string& id);  // in OpenWebUI löschen; offener Chat → neuer Chat
    void OpenChat(const std::string& id); // alten Chat laden und dort weitermachen
    // Offenen Chat neu aus OpenWebUI holen (dort weitergeführt). Nur im Ruhezustand, ohne Vorlesen.
    void RefreshChat();
    bool can_refresh() const;
    // Anderen Zweig an dieser Nachricht zeigen (dir −1/+1); lädt den Chat und folgt dem Zweig bis zur neuesten Antwort
    void SwitchBranch(const std::string& msg_id, int dir);
    bool refreshing() const { return refresh_req_ != 0; }
    bool remote_running() const { return remote_running_; }
    // Ohne Netz gestellte Fragen (höchstens kMaxQueued); gehen der Reihe nach ab, sobald das Netz da ist
    struct QueuedQuestion {
        std::string text;
        bool web = false;
    };
    // Warteschlange über Neustarts (NVS „q_queue“): gehört zum Chat chat (leer = neuer Chat)
    static std::string SerializeQueue(const std::string& chat, const std::vector<QueuedQuestion>& q);
    static std::vector<QueuedQuestion> ParseQueue(std::string_view s, std::string* chat);
    const std::vector<QueuedQuestion>& queued_questions() const { return queue_; }
    std::string queued_question() const { return queue_.empty() ? std::string() : queue_.front().text; }
    void DropQueuedQuestion();  // alle verwerfen
    static constexpr const char* kQueuedId = "queued";  // Platzhalter im Gespräch („queued“, „queued1“ …)
    static constexpr size_t kMaxQueued = 5;
    static bool IsQueuedId(const std::string& id) { return id.rfind(kQueuedId, 0) == 0; }
    // Notizen in OpenWebUI (/api/v1/notes). Ohne Netz gespeicherte Notizen warten in der Warteschlange.
    void LoadNotes();
    void SearchNotes(std::string query);
    void OpenNote(const std::string& id);  // vollständig laden → open_note()
    void CloseNote() { open_note_.reset(); open_note_id_.clear(); }
    // id leer = neue Notiz; Titel leer = aus der ersten Zeile
    void SaveNote(const std::string& id, std::string title, std::string md);
    void DeleteNote(const std::string& id);
    void TogglePinNote(const std::string& id);
    void DiscussNote(const std::string& md);  // neuer Chat, die Notiz als erste Frage
    const std::vector<NoteSummary>& notes() const { return notes_; }
    bool notes_loading() const { return notes_req_ != 0; }
    const std::string& note_query() const { return note_query_; }
    const std::optional<NoteSummary>& open_note() const { return open_note_; }
    bool note_loading() const { return note_req_ != 0; }
    size_t notes_queued() const;
    // Foto vom Handy (über den Hub): geht mit der nächsten Frage an das Modell
    void CheckPhoto();                    // beim Hub nachsehen (Tick tut das alle 10 s)
    void DropPhoto();                     // verwerfen, auch im Hub
    const std::optional<HubPhoto>& photo() const { return photo_; }
    // Bücher (EPUB im Hub, Kapitel als Markdown)
    void LoadBooks();
    void OpenChapter(const std::string& book_id, int chapter);  // 0-basiert
    const std::vector<BookInfo>& books() const { return books_; }
    const std::vector<std::string>& book_folders() const { return book_folders_; }
    bool books_loading() const { return books_req_ != 0; }
    bool has_hub() const { return !cfg_.hub_url.empty(); }
    // Einfache Hub-Anfrage für den Abgleich (Ui: TickHubSync). status 0 = keine Verbindung.
    void HubCall(const char* method, const std::string& path, std::string body,
                 std::function<void(int status, std::string& resp)> done,
                 std::vector<std::pair<std::string, std::string>> headers = {});  // ohne: JSON
    struct Chapter { std::string book_id; int index = -1; std::string text; bool loading = false, failed = false; };
    const Chapter& chapter() const { return chapter_; }
    // Offline-Speicher (offline_cache.h): Kapitel, Chats, Listen. Stand > 0 = aus dem Speicher (Unix-Zeit)
    OfflineCache& offline() { return *cache_; }
    int64_t books_offline() const { return books_offline_; }
    int64_t chats_offline() const { return chats_offline_; }
    int64_t chat_offline() const { return chat_offline_; }
    int64_t inbox_offline() const { return inbox_offline_; }
    std::string OfflineLabel(int64_t saved) const;  // „Offline – Stand von 14:05“
    int offline_chapters(const BookInfo& b) const;  // gespeicherte Kapitel dieses Buchs
    void DownloadBook(const std::string& book_id);  // alle Kapitel für offline laden (Fortschritt: book_download)
    struct BookDownload { std::string book_id; int total = 0, done = 0; bool active = false; };
    const BookDownload& book_download() const { return book_dl_; }
    static std::string ChapterKey(const std::string& book_id, int chapter) {
        return book_id + "/" + std::to_string(chapter);
    }
    // Erinnerungen (reminders.h): „Erinnere mich …“ in SubmitText, Liste, fällige, Abgleich mit dem Hub
    const ReminderList& reminders() const { return reminders_; }
    void AddReminder(int64_t at, std::string text);
    void DoneReminder(const std::string& id);            // erledigt oder gelöscht
    void SnoozeReminder(const std::string& id, int min);  // später erneut
    const Reminder* due_reminder() const;                 // fällig und noch nicht erledigt
    void SyncReminders();                                 // mit dem Hub abgleichen (Tick: alle 5 min, nach Änderung)

    // Wörterbuch im Reader: kurze Erklärung eines Worts im Satz (einmalige Anfrage, kein Chat in OpenWebUI)
    struct Lookup {
        std::string word, sentence, text;  // text: Erklärung (leer, solange busy)
        bool open = false, busy = false, failed = false, offline = false, saved = false;
    };
    const Lookup& lookup() const { return lookup_; }
    void LookupWord(std::string word, std::string sentence);
    void CloseLookup();
    void SaveVocab();  // Wort mit Erklärung an die Notiz „Vokabeln“ anhängen

    // Audio-Test (Einstellungen): Ton abspielen; 3 s aufnehmen und abspielen. Nur, wenn kein Gespräch läuft.
    struct AudioTest {
        bool recording = false, playing = false;
        int64_t until = -1;      // Ende der Aufnahme (NowMs)
        float level = -1;        // aktueller Pegel 0–1 während der Aufnahme
        float peak = 0;          // lautester Pegel der letzten Aufnahme
        double seconds = 0;      // Länge der letzten Aufnahme
        bool done = false;       // letzte Aufnahme ausgewertet
    };
    static constexpr int64_t kAudioTestMs = 3000;
    const AudioTest& audio_test() const { return audio_test_; }
    AudioStatus audio_status() const { return p_.audio_out.Status(); }
    bool AudioTestTone();
    bool AudioTestRecord();
    static std::string ToneWav(int hz, int ms, int rate = 16000);
    std::string AudioTestResult() const;  // „Aufnahme 3,0 s, lautester Pegel 35 %“ (leer = noch keine)
    // Rahmentasten messen: Rohpunkte von Berührungen außerhalb des Bildschirms (höchstens 10, neueste zuletzt)
    void AddEdgeTouch(int x, int y);
    void ClearEdgeTouches();
    const std::vector<std::pair<int, int>>& edge_touches() const { return edge_touches_; }

    // Hörbuch: ein Buch kapitelweise vorlesen (Sprachausgabe von OpenWebUI), mit Schlaf-Timer. block ist der
    // Markdown-Block des Kapitels, der gerade klingt (Reader blättert mit); die Stelle steht in „listen:<id>“.
    struct Audiobook {
        std::string book_id;
        int chapter = -1, block = -1;
        bool active = false;
        bool loading = false;   // nächstes Kapitel wird geholt
        int timer_min = 0;      // 0 aus, -1 bis Kapitelende, sonst Minuten
        int64_t timer_end = 0;  // NowMs
        bool stopping = false;  // Timer abgelaufen: was schon klingt, läuft aus
    };
    const Audiobook& audiobook() const { return book_; }
    bool ReadBook(const std::string& book_id, int chapter, int from_block);  // false = ohne Netz
    void StopBook();
    void SetBookTimer(int minutes);   // 0 aus, -1 Kapitelende
    int book_minutes_left() const;    // -1 ohne Minuten-Timer
    static bool ClockValid(int64_t unix_s) { return unix_s > 1735689600; }  // nach 2025-01-01: Uhr gestellt
    std::string TakeNotice() { std::string t; t.swap(notice_); return t; }
    // Mitteilungen aus OpenWebUI (Briefings, Kanäle, Posteingang), gesammelt vom Hub (app_inbox.cc)
    void LoadInbox();                                   // sofort nachsehen (Tick: wach 60 s, Standby nach Einstellung)
    void SetInboxSchedule(bool on, int standby_min);    // aus den Geräteeinstellungen
    void SetStandby(bool standby);                      // Standby: seltener nachsehen
    const std::vector<InboxItem>& inbox() const { return inbox_.items; }
    int inbox_unread() const { return inbox_.unread; }
    bool inbox_quiet() const { return inbox_.quiet; }
    const InboxItem* inbox_item(const std::string& id) const;
    std::vector<std::string> TakeInboxNews();           // neu angekommene, ungelesene (für den Hinweis), neueste zuerst
    void MarkInboxRead(const std::string& id);
    void ReplyInbox(const std::string& id, std::string text);  // Kanal-Antwort über den Hub; Ergebnis als Notice
    bool inbox_replying() const { return inbox_reply_req_ != 0; }
    // Werkstatt: Aufträge an den lokalen Coding-Agenten (über den Hub, siehe docs/werkstatt.md)
    void CheckWorkshop();                          // meldet der Hub eine Werkstatt? (Start, dann alle 10 min)
    bool workshop_available() const { return ws_available_; }
    void LoadWorkshop(bool quiet = false);         // Aufgabenliste (quiet: ohne Hinweis bei Fehlern)
    void OpenWorkshopTask(const std::string& id);  // Details laden und live mitlesen
    void CloseWorkshopTask();
    void WorkshopSubmit(std::string text, bool plan = false);  // neuer Auftrag (plan: erst planen); danach offen
    void WorkshopReply(std::string text);          // Nachbessern der offenen Aufgabe
    void WorkshopAction(const std::string& action);  // accept | approve | discard | abort | revert
    const std::vector<WorkshopTask>& workshop_tasks() const { return ws_tasks_; }
    int workshop_attention() const;                // Aufträge, die auf mich warten (bereit, Plan bereit)
    const std::string& workshop_preview() const { return ws_preview_; }
    const std::optional<WorkshopDetail>& workshop_task() const { return ws_task_; }
    bool workshop_loading() const { return ws_list_req_ != 0 || (ws_task_req_ != 0 && !ws_task_); }
    bool workshop_busy() const { return ws_action_req_ != 0; }
    std::string WorkshopPreviewUrl() const;        // Vorschau im Hub (für den QR-Code)
    // „Notiz: …“ gesprochen oder getippt → als Notiz speichern statt fragen
    static bool IsNotePrefix(std::string_view text, std::string* rest);
    void Tick(int64_t now_ms);            // regelmäßig aus der UI-Schleife (liest laufende Antworten mit)
    void Ask(std::string text, bool force_web);  // Schnellstart: Frage senden, Websuche wahlweise erzwingen
    void SetQuickActions(std::string_view json); // Kacheln aus dem Hub ({"actions":[…]}); leer = Vorgaben
    // Meeting-Aufnahme
    void MeetingStart();
    void MeetingPause(bool pause);
    void MeetingStop();
    void MeetingSummarize();               // neuer Chat: Transkript + Bitte um Zusammenfassung
    void MeetingDiscard();
    const MeetingState& meeting() const { return meeting_; }
    std::string MeetingTranscript() const; // mit Zeitmarken [mm:ss]
    // Bilder: RequestImage startet das Laden (im Datensparmodus erst auf Tippen: LoadImageNow)
    const ImageSlot* RequestImage(const std::string& url);
    size_t images_ready() const {
        size_t n = 0;
        for (const auto& [u, s] : images_) n += s.state == ImageSlot::State::Ready;
        return n;
    }
    void LoadImageNow(const std::string& url);

    // Zustand
    ConvState state() const { return fsm_.state(); }
    const std::vector<UiMessage>& messages() const { return messages_; }
    const std::vector<std::string>& follow_ups() const { return follow_ups_; }
    const WordSuggest& words() const { return words_; }  // Wortvorschläge der Tastatur
    // Eigene Wörter vergessen (Hub: Antwort auf den Gerätebericht, siehe hub_sync.h); speichert sofort
    void ForgetWords(std::string_view hub_json);
    const std::vector<ModelInfo>& models() const { return models_; }
    const ModelInfo* current_model() const;
    const std::optional<AppError>& error() const { return error_; }
    NetLink link() const { return link_; }
    const TransferPolicy& policy() const { return policy_; }
    const DataUsage& data_usage() const { return usage_; }
    const std::string& chat_id() const { return chat_id_; }
    const AppConfig& config() const { return cfg_; }
    const std::vector<QuickAction>& quick_actions() const { return quick_.empty() ? quick_default_ : quick_; }
    int64_t unix_now() const { return p_.system.UnixSeconds(); }
    const std::vector<ChatSummary>& chats() const { return chats_; }
    bool chats_loading() const { return chats_req_ != 0; }
    bool chats_more() const { return chats_more_; }
    // Werkzeug läuft (nativ vom Server gemeldet) oder das Modell schreibt gerade einen verborgenen Block
    bool tool_running() const { return !native_tool_.empty() || filter_.inside(); }
    const std::string& tool_name() const { return native_tool_; }
    // Letzte Statusmeldung des laufenden Durchlaufs (Werkzeug/Websuche), übersetzt; leer = keine
    const std::string& live_status() const { return live_status_; }
    bool live_status_done() const { return live_status_done_; }

    // Messpunkte für das Latenz-Budget (ms seit Start des Durchlaufs, -1 = noch nicht)
    struct Latency { int64_t transcript = -1, first_token = -1, first_audio = -1; };
    const Latency& latency() const { return latency_; }

private:
    struct TtsItem {
        std::string text;
        std::string audio;
        uint32_t req = 0;
        int block = -1;  // Hörbuch: Markdown-Block des Kapitels
        bool requested = false, done = false, failed = false;
        int status = 0;
    };

    void Notify(uint32_t d) { if (on_change) on_change(d); }
    HttpRequest MakeRequest(const char* method, const std::string& path, std::string body = {},
                            const char* content_type = "application/json");
    uint32_t Send(HttpRequest req, HttpHandlers h);
    bool CheckNetwork();
    void SetError(StrId id, std::string detail = {}, bool fatal = true);
    void HandleHttpFailure(int status, HttpError err, const std::string& body, StrId missing_feature);
    std::string NewId();

    void LoadModels();
    void StartTurn(std::string text);
    void OnDelta(std::string_view d);
    void OnStreamEnd(bool ok);
    void AbortTurn();
    void QueueSentence(const std::string& s);
    void PumpTts();
    void PumpPlayback();
    void MaybeSpeechDone();
    void SaveChat();
    void FetchFollowUps();
    void Transcribe(std::string wav);
    void FinishRecording();
    void TickHandsFree();
    static constexpr float kHandsFreeSpeech = 0.03f;     // Pegel ab hier = Sprache
    static constexpr int64_t kHandsFreePauseMs = 900;     // so lange still = Frage zu Ende
    static constexpr int64_t kHandsFreeNoSpeechMs = 6000; // keine Sprache: abbrechen
    static constexpr int64_t kHandsFreeMaxMs = 20000;     // längste Frage
    static constexpr int64_t kHandsFreeBlindMs = 6000;    // ohne Pegelmessung
    std::string_view SttLanguage() const { return cfg_.lang == UiLang::De ? "de" : "en"; }
    void PollLive();
    void OnLive(const LiveMessage& lm);
    void FinishNativeTurn();
    void MeetingCut(bool final_cut);
    void MeetingPump();
    MeetingState meeting_;
    int64_t meeting_chunk_start_ = 0;  // Systemzeit, ab der der laufende Abschnitt zählt
    int64_t meeting_tick_ = 0;
    int64_t meeting_retry_ = 0;
    uint32_t meeting_req_ = 0;
    std::string turn_display_;          // Anzeigetext für die nächste Frage (leer = gesendeter Text)
    std::vector<UiMessage::Image> TakeEmbedImages(const std::string& msg_id, const std::vector<EmbedImage>& in);
    UiMessage FromLoaded(const LoadedMessage& m);  // geladene Nachricht → Anzeige (ohne verborgene Blöcke)
    bool MergeLoaded(const LoadedChat& chat);
    void MarkChatSeen();
    void QueueQuestion(std::string text);
    void SendQueuedQuestion();
    void ReloadChat(const std::string& via);  // GET des offenen Chats; via = gewählter Zweig  // Stand des offenen Chats auf dem Gerät gesehen (Start: „im Web weitergeführt“)     // geladenen Zweig übernehmen; true = etwas geändert
    void DropPinnedImages();
    void PumpImages();
    void StartImage(const std::string& url);
    void EvictImages();
    std::map<std::string, ImageSlot> images_;
    std::deque<std::string> image_queue_;
    int images_loading_ = 0;
    void StopNative(bool cancel_on_server);
    int MonthKey() const;

    Platform& p_;
    AppConfig cfg_;
    ConversationFsm fsm_;
    UrlSelector urls_;
    LinkState link_state_;
    NetLink link_ = NetLink::Wifi;
    TransferPolicy policy_;
    DataUsage usage_;

    std::vector<ModelInfo> models_;
    std::vector<UiMessage> messages_;
    std::vector<std::string> follow_ups_;
    WordSuggest words_;
    int64_t words_saved_ = -1;  // gedrosseltes Speichern des gelernten Wortschatzes
    void SaveWords(bool force);
    std::optional<AppError> error_;

    // laufender Durchlauf
    SseParser sse_;
    std::string pending_model_;  // Standard-Assistent für den nächsten neuen Chat
    // Relay über den Hub: laufende Nachricht als SSE statt eigener Abfrage
    SseParser relay_sse_{[this](const SseEvent& e) { OnRelayEvent(e); }};
    uint32_t relay_req_ = 0;
    HttpHead relay_head_;
    int64_t relay_off_until_ = 0;  // Hub ohne Relay (ältere Version): eine Weile nicht versuchen
    void StartRelay();
    void OnRelayEvent(const SseEvent& e);
    ChatStreamDecoder decoder_;
    SentenceSplitter splitter_;
    uint32_t chat_req_ = 0, stt_req_ = 0, followup_req_ = 0, save_req_ = 0;
    int64_t stt_tail_due_ = -1;
    bool hf_active_ = false;
    int64_t hf_start_ = 0, hf_voice_ = -1;  // Freihand: Beginn, letzte Sprache
    std::string live_status_;
    bool live_status_done_ = true;
    bool read_aloud_ = false;    // Vorlesen aus dem Lesemodus (kein Gesprächszug)
    bool dictate_ = false;       // laufende Aufnahme ist ein Diktat für die Tastatur
    std::string dictation_;      // fertiges Diktat, bis die Tastatur es abholt  // Nachlauf der Aufnahme nach dem Loslassen
    HttpHead chat_head_;
    std::string chat_error_body_;
    bool stream_done_ = true;
    bool speech_this_turn_ = false;
    std::deque<TtsItem> tts_;
    size_t next_play_ = 0;
    int64_t turn_start_ = 0;
    Latency latency_;

    // Verlauf in OpenWebUI
    std::string chat_id_;
    std::vector<ChatTurn> turns_;
    bool save_pending_ = false;
    std::vector<uint32_t> owned_reqs_;  // zum Aufräumen im Destruktor
    uint32_t chat_gen_ = 0;             // zählt neue Chats: späte Antworten des alten Chats ignorieren
    bool force_web_ = false;
    std::vector<QuickAction> quick_, quick_default_;
    std::string base_parent_;           // geladener Chat: letzte Nachricht des Zweigs (neue hängen dort an)
    StreamTagFilter filter_;

    // nativer Ablauf
    std::string session_id_;            // kennzeichnet das Gerät gegenüber OpenWebUI
    std::string native_parent_;         // letzte Antwort im Zweig: dort hängt die nächste Frage an
    std::string live_msg_id_;           // Antwort, die gerade mitgelesen wird
    std::string native_tool_;
    bool native_turn_ = false;
    uint32_t poll_req_ = 0;
    int64_t poll_due_ = -1, followups_until_ = 0, now_ = 0;
    int poll_failures_ = 0;

    // Chat-Liste
    std::vector<ChatSummary> chats_;      // angezeigt: angepinnte, dann die Seiten der Liste
    std::vector<ChatSummary> pinned_, recent_;
    std::string chat_query_;
    uint32_t chats_req_ = 0, pinned_req_ = 0, open_req_ = 0, refresh_req_ = 0;
    bool remote_running_ = false;
    std::string branch_chosen_;
    std::vector<QueuedQuestion> queue_;
    void DropQueuedPlaceholders();
    void MergeChats();
    int chats_page_ = 0;
    bool chats_more_ = false;

    // Notizen
    std::vector<NoteSummary> notes_;
    std::string note_query_, open_note_id_, notice_;
    std::optional<NoteSummary> open_note_;
    uint32_t notes_req_ = 0, note_req_ = 0;
    bool notes_flushing_ = false;
    std::optional<HubPhoto> photo_;
    std::string photo_dropped_;           // verworfen: nicht erneut übernehmen
    uint32_t photo_req_ = 0, books_req_ = 0, chapter_req_ = 0;
    int64_t photo_due_ = 0;
    std::vector<BookInfo> books_;
    std::vector<std::string> book_folders_;
    Chapter chapter_;
    HttpRequest HubRequest(const char* method, const std::string& path);
    void FetchReq(HttpRequest req, size_t max, std::function<void(const HttpHead&, HttpError, std::string&)> done,
                  uint32_t* slot = nullptr);
    void Fetch(const char* method, const std::string& path, std::string body, size_t max,
               std::function<void(const HttpHead&, HttpError, std::string&)> done, uint32_t* slot = nullptr);
    void QueueNote(const std::string& id, const std::string& title, const std::string& md);
    void FlushNotes();
    void SetNotice(std::string t) { notice_ = std::move(t); Notify(kDirtyNotice); }
    // Werkstatt
    bool ws_available_ = false;
    int64_t ws_check_due_ = -1;
    std::vector<WorkshopTask> ws_tasks_;
    std::string ws_preview_, ws_open_id_;
    std::optional<WorkshopDetail> ws_task_;
    uint32_t ws_list_req_ = 0, ws_task_req_ = 0, ws_action_req_ = 0, ws_events_req_ = 0, ws_check_req_ = 0;
    bool ws_refetch_ = false;
    int64_t ws_events_due_ = -1;  // Ereignisstrom neu aufbauen (nach Abbruch, solange die Aufgabe läuft)
    HttpHead ws_events_head_;
    SseParser ws_sse_{[this](const SseEvent& e) { OnWorkshopEvent(e); }};
    void FetchWorkshopTask();
    void StartWorkshopEvents();
    void OnWorkshopEvent(const SseEvent& e);
    void WorkshopPost(const std::string& path, std::string body);
    void TickWorkshop(int64_t now_ms);
    // Mitteilungen
    InboxFeed inbox_;
    std::vector<std::string> inbox_known_, inbox_news_;
    bool inbox_on_ = true, inbox_standby_ = false, inbox_loaded_ = false;
    int inbox_standby_min_ = 15;
    int64_t inbox_due_ = -1;
    uint32_t inbox_req_ = 0, inbox_reply_req_ = 0;
    void TickInbox(int64_t now_ms);
    // Erinnerungen
    ReminderList reminders_;
    Lookup lookup_;
    Audiobook book_;
    int tag_block_ = -1;                 // Hörbuch: Block der Sätze, die gerade in den Splitter gehen
    std::vector<int> book_played_;
    int book_last_left_ = -2;            // zuletzt gemeldete Restminuten (Anzeige jede Minute)       // Block je an die Wiedergabe gegebenem Clip (dieses Kapitel)
    void StartBookChapter(int from_block);
    void TickBook();
    uint32_t lookup_req_ = 0;
    AudioTest audio_test_;
    std::vector<std::pair<int, int>> edge_touches_;
    void TickAudioTest();
    std::string reminder_fired_;  // zuletzt gemeldete fällige (Haptik nur einmal)
    int64_t rem_sync_due_ = 0;
    bool rem_sync_busy_ = false;
    void SaveReminders();
    void TickReminders(int64_t now_ms);
    // Offline
    std::unique_ptr<MemFileStore> mem_files_;
    std::unique_ptr<OfflineCache> cache_;
    int64_t books_offline_ = 0, chats_offline_ = 0, chat_offline_ = 0, inbox_offline_ = 0;
    std::deque<std::pair<std::string, int>> dl_queue_;  // Kapitel, die noch geladen werden (Buch, Kapitel)
    uint32_t dl_req_ = 0;
    BookDownload book_dl_;
    std::string restore_chat_;  // Warteschlange gehört zu diesem Chat: erst öffnen, dann senden
    int64_t restore_due_ = 0;
    struct InboxOp { char kind = 'r'; std::string id, text; };  // r = gelesen, a = Antwort
    std::vector<InboxOp> inbox_ops_;
    bool inbox_ops_req_ = false;
    static bool IsOfflineError(int status, HttpError e) {
        return e != HttpError::None || status == 502 || status == 503 || status == 504;
    }
    void NoticeOffline(int64_t saved);
    void QueueChapters(const std::string& book_id, int from, int count);
    void PumpDownloads();
    void SaveQueue();
    void RestoreQueue();
    void ShowQueuedPlaceholders();
    void SaveInboxOps();
    void LoadInboxOps();
    std::string AccountKey() const;  // kurzer Hash des API-Schlüssels (Listen je Konto)
    void FlushInboxOps();
    void ApplyInboxOps();
    std::string InboxCacheKey() const;
    bool ApplyOpenedChat(const std::string& raw, int64_t offline_saved);  // false = unlesbar
};

// multipart/form-data mit einer Datei (für die Transkription), optional mit Textfeld "language"
std::string BuildMultipartFile(std::string_view boundary, std::string_view field, std::string_view filename,
                               std::string_view content_type, std::string_view data,
                               std::string_view language = {});

}  // namespace owui
