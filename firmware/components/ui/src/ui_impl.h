// SPDX-License-Identifier: MIT
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "owui/markdown_blocks.h"
#include "ui_internal.h"

namespace owui::ui {

struct Ui::Impl {
    Impl(AppController& a, lv_display_t* d, RefreshPlanner* p) : app(a), disp(d), planner(p) {}

    AppController& app;
    lv_display_t* disp;
    RefreshPlanner* planner;
    DeviceStatus dev;
    Screen screen = Screen::Conversation;
    lv_obj_t* root = nullptr;

    // Statusleiste
    lv_obj_t* st_time = nullptr;
    lv_obj_t* st_net = nullptr;
    lv_obj_t* st_batt = nullptr;
    lv_obj_t* st_speech = nullptr;
    void RefreshSpeechIcon();
    lv_obj_t* st_model = nullptr;

    // Gespräch
    struct MsgView {
        std::string key;
        lv_obj_t* obj;
    };
    lv_obj_t* content = nullptr;
    Pager pager;
    std::vector<MsgView> msg_views;   // eine je Nachricht; obj == nullptr: (noch) nicht gezeigt
    static constexpr int kShownMessages = 40;  // lange Chats: nur die letzten Nachrichten aufbauen (Speicher, Tempo)
    int msg_first = -1;                // erste gezeigte Nachricht; -1 = beim nächsten Aufbau festlegen
    lv_obj_t* older_btn = nullptr;
    bool older_more = false;           // „Ältere Nachrichten“ getippt: msg_first nicht neu festlegen
    lv_obj_t* followups = nullptr;
    lv_obj_t* tail = nullptr;   // Leerraum am Ende, damit eine neue Frage oben auf der Seite stehen kann
    int anchor_idx = -1;        // Ansicht der aktuellen Frage
    bool follow_anchor = false; // Seite bleibt an der Frage, bis selbst geblättert wird
    lv_obj_t* strip = nullptr;
    lv_obj_t* strip_label = nullptr;
    lv_obj_t* strip_stop = nullptr;
    lv_obj_t* strip_refresh = nullptr;  // offener Chat: aus OpenWebUI nachladen
    Screen built_screen = Screen::Sleep;
    int64_t start_chats_at = -1;
    int64_t last_home_ms = -1;  // HOME zweimal auf dem Start = letzter Chat  // Startbildschirm: Chat-Liste zuletzt still geladen (ms)  // zuletzt aufgebauter Bildschirm (Rückkehr in den Chat erkennen)
    lv_obj_t* page_label = nullptr;
    lv_obj_t* listen = nullptr;
    lv_obj_t* error_box = nullptr;
    lv_obj_t* talk_label = nullptr;
    std::string last_user_id;
    std::string followups_key;

    // Bilder in Antworten (Platzhalter, bis geladen)
    struct ImgView {
        lv_obj_t* holder;
        std::string url, alt;
        int shown = -1;  // zuletzt gezeigter Zustand
        int max_w = 0, max_h = 0;
        bool caption = false;  // Bildunterschrift zeigen (Galerie)
        bool open = true;      // Antippen öffnet die Bildansicht (Seitenansicht im Reader: nein, Tippen blättert)
    };
    std::vector<ImgView> img_views;
    std::map<std::string, std::weak_ptr<struct ImgBuf>> img_bufs;
    std::string viewer_url;
    int viewer_return_scroll = -1;
    Screen viewer_back = Screen::Conversation;  // Bildansicht kehrt hierhin zurück (Gespräch oder Reader)
    void AddImage(lv_obj_t* holder, const std::string& url, const std::string& alt, int max_w = 0, int max_h = 0,
                  bool caption = false, bool open = true);
    void FillImage(ImgView& v);
    void FillImageContent(ImgView& v);
    void RefreshImages();
    lv_obj_t* ShowGray(lv_obj_t* parent, const std::string& url, const GrayImage& src, int max_w, int max_h);
    void OpenImage(const std::string& url);
    void BuildImageViewer();

    // Meeting
    lv_obj_t* mt_time = nullptr;
    lv_obj_t* mt_status = nullptr;
    lv_obj_t* mt_progress = nullptr;
    lv_obj_t* mt_text = nullptr;
    int mt_phase = -1;
    void BuildMeeting();
    void RefreshMeeting();

    // Tastatur
    lv_obj_t* ta = nullptr;
    lv_obj_t* kb = nullptr;
    int kb_layer = 0;   // 0 Buchstaben, 1 Zahlen
    bool shift = false;
    std::vector<std::string> kb_text;
    std::vector<const char*> kb_map;
    std::string kb_draft;
    bool kb_search = false;          // Tastatur für die Chat-Suche geöffnet
    std::string chat_menu_id;        // Chat, dessen Aktionen (Anpinnen/Löschen) aufgeklappt sind
    bool chat_delete_armed = false;  // „Löschen“ einmal getippt: zweiter Tipp löscht
    void RebuildChats();             // Neuaufbau, Seite der Liste bleibt
    lv_obj_t* sugg = nullptr;           // Leiste über der Tastatur
    std::vector<std::string> sugg_words;  // aktuell gezeigte Wortvorschläge
    std::string sugg_shown;             // Zustand der Leiste (gegen unnötiges Neuzeichnen)
    void RefreshSuggestions();
    void ChooseWord(const std::string& w);
    void InsertDictation(const std::string& text);

    // Quellen einer Antwort
    std::string src_msg;            // id der Nachricht
    int src_return_scroll = -1;
    void OpenSources(const std::string& msg_id);
    void BuildSources();
    void CloseSources();  // zurück an dieselbe Stelle im Gespräch

    // Lesemodus: Antwort, Notiz oder Buchkapitel seitenweise
    enum class ReaderKind { Message, Note, Book, Inbox };
    ReaderKind reader_kind = ReaderKind::Message;
    std::string reader_msg;          // id der Antwort, Notiz bzw. des Buchs
    int reader_chapter = 0;          // Buch: Kapitel (0-basiert)
    Screen reader_back = Screen::Conversation;
    int reader_return_scroll = -1;
    lv_obj_t* reader_col = nullptr;  // Blöcke des Texts (ein Kind je Markdown-Block)
    lv_obj_t* reader_bar = nullptr;  // Leiste: Schrift, Vorlesen, Schließen
    lv_obj_t* reader_speak = nullptr;  // Knopf Vorlesen/Stoppen
    lv_obj_t* reader_timer = nullptr;  // Hörbuch: Schlaf-Timer
    lv_obj_t* reader_head = nullptr;   // Kopfzeile (Titel bzw. „Liest vor · noch N min“)
    std::string reader_head_base;
    size_t ReaderFirstBlock();
    bool ListeningHere() const;        // Hörbuch läuft für das offene Buch
    std::string TimerText() const;
    std::string ReaderHeadText() const;
    void AudiobookChanged(uint32_t dirty);
    int reader_jump = 0;             // nach dem Aufbau auf diese Seite springen (-1 = letzte)
    bool reader_toast = false;       // „Weiter auf Seite …“ zeigen
    // Seitenansicht (PDF als Seitenbilder): ein Bild je Bildschirmseite statt umbrochenem Text
    std::vector<std::string> reader_pages;  // Bild-Adressen des Kapitels
    int reader_page = 0;                    // aktuelle Seite im Kapitel (0-basiert)
    bool ReaderPageView() const;
    void OpenReader(const std::string& msg_id);
    void OpenNoteReader(const std::string& note_id);
    void OpenBook(const std::string& book_id, int chapter = -1, int page = 0);  // -1 = Lesestand
    void BuildReader();
    void ApplyReaderJump();
    void CloseReader();
    void SaveBookmark();
    void ReaderTurn(bool fwd);
    void ReaderReadAloud();
    void UpdateReaderSpeak();
    std::string ReaderText() const;
    std::string ReaderTitle() const;
    static constexpr size_t kReaderMinChars = 1200;  // ab hier steht „Lesen ›“ unter der Antwort

    // Notizen
    std::string note_menu_id;        // Notiz mit aufgeklappten Aktionen
    bool note_delete_armed = false;
    bool kb_note_search = false;     // Tastatur für die Notizsuche
    std::string note_edit_id;        // NoteEdit: bearbeitete Notiz (leer = neu)
    std::string note_draft;
    bool Typing() const { return screen == Screen::Keyboard || screen == Screen::NoteEdit; }
    void OpenNotes();
    void BuildNotes();
    void RebuildNotes();
    void EditNote(const std::string& id, const std::string& text);

    // Bücher
    std::string lib_toc;             // Buch, dessen Inhaltsverzeichnis gezeigt wird (leer = Bücherliste)
    std::string lib_dir;             // geöffneter Ordner der Bibliothek (leer = oberste Ebene)
    void OpenLibrary();
    void BuildLibrary();

    // Mitteilungen aus OpenWebUI (ui_inbox.cc)
    std::string inbox_reply_id;      // Tastatur mit kb_workshop == 3: Antwort auf diese Mitteilung
    void OpenInbox();
    void BuildInbox();
    void OpenInboxItem(const std::string& id);
    void ReplyToInbox(const std::string& id);  // Tastatur für die Antwort öffnen
    void InboxChanged(uint32_t dirty);         // neue Mitteilungen: Hinweis, Listen und Standby nachziehen
    void SleepInbox(lv_obj_t* parent);          // Standby: neueste ungelesene unter der Uhr
    void ApplyInboxSchedule();
    bool InboxCard(lv_obj_t* parent);           // Startbildschirm: neueste ungelesene als Karte
    void BuildStart(lv_obj_t* parent);          // leeres Gespräch: Begrüßung, Für dich, Schnellstart, Funktionen

    // Wörterbuch im Reader (ui_lookup.cc)
    lv_obj_t* lookup_box = nullptr;
    bool reader_long = false;        // langer Druck: das folgende Antippen nicht als Blättern werten
    bool ReaderLongPress();          // Wort unter dem Finger nachschlagen
    void ShowLookup();               // Fenster je nach app.lookup()

    // Erinnerungen (ui_reminders.cc)
    lv_obj_t* rem_card = nullptr;    // fällige Erinnerung über dem Bildschirm
    std::string rem_card_id;
    void ReminderCard();             // zeigen/schließen je nach app.due_reminder()
    void CloseReminderCard();
    bool NextReminderLine(lv_obj_t* parent);  // Startbildschirm: nächste Erinnerung
    void OpenReminders();
    void BuildReminders();
    void RemindersChanged(uint32_t dirty);

    // Werkstatt (lokaler Coding-Agent über den Hub)
    int kb_workshop = 0;             // Tastatur: 1 neuer Auftrag, 2 Nachbessern, 3 Antwort auf eine Mitteilung, 4 Auftrag erst planen, 5 Frage zur Buchseite
    std::string book_ask_context;    // kb_workshop == 5: Text der Seite mit Buch und Kapitel
    std::string ReaderPageText(size_t max_chars);  // sichtbarer Text der aktuellen Seite (Lesemodus)
    void MarkReaderPage();                          // Buch: Stelle merken (lokal und als Notiz)
    void AskAboutReaderPage();                      // Buch: Tastatur für eine Frage zur Seite
    bool ws_detail = false;          // offene Aufgabe statt Liste
    bool ws_accept_armed = false;    // „Übernehmen“ einmal getippt: zweiter Tipp übernimmt
    bool ws_show_done = false;       // Werkstatt-Liste: erledigte Aufträge aufgeklappt
    bool ws_qr = false;              // QR-Code zur Vorschau zeigen
    void BranchBar(lv_obj_t* parent, const UiMessage& m);
    void OpenWorkshop();
    void OpenWorkshopTask(const std::string& id);
    void BuildWorkshop();
    void BuildWorkshopTask();
    void WorkshopSteps(lv_obj_t* parent, const WorkshopDetail& t);
    void RebuildWorkshop();

    // Foto vom Handy: Vorschau über dem Textfeld bzw. im leeren Gespräch
    void PhotoStrip(lv_obj_t* parent, int w, int h);

    // Listen
    Pager list;

    // Geräteeinstellungen, Licht, Standby
    DeviceSettings ds;
    PowerPolicy power{ds};
    int hw_light = -1, hw_warmth = -1, hw_volume = -1;
    PowerMode hw_mode = PowerMode::Active;
    int hw_deep = -1;   // zuletzt an die Plattform gemeldet (-1 = noch nie)
    PowerMeter meter;   // mittlerer Akkustrom je Zustand für den Hub-Bericht
    int64_t meter_due = 0;
    PowerMode CurrentPowerMode() const;
    Screen sleep_return = Screen::Conversation;
    bool soft_build = false;
    bool setup_reset_armed = false;
    bool from_settings = false;  // Assistenten/Netz aus den Einstellungen geöffnet  // Neuaufbau ohne Vollrefresh (Einstellung geändert)
    lv_obj_t* quick = nullptr;
    lv_obj_t* quick_sheet = nullptr;
    lv_obj_t* toast_box = nullptr;
    int64_t toast_hide = 0;
    // Tasten: Halten erkennen (Index = Key)
    int64_t key_down[7] = {-1, -1, -1, -1, -1, -1, -1};
    bool key_long[7] = {};
    bool key_swallow[7] = {};
    int64_t key_repeat = 0;
    std::vector<lv_indev_t*> watched;
    Screen HomeScreen() const { return dev.docked ? Screen::Dock : Screen::Conversation; }
    void LoadSettings();
    void SaveSettings();
    void ApplyHardware(bool force = false);
    void ChangeVolume(int delta);
    void ChangeLight(int delta);
    void ShowToast(const std::string& text);
    void OpenQuick();
    void CloseQuick();
    void FillQuick();
    void GoToSleep();
    void Wake();
    // Abgleich mit dem Hub (ui_hubsync.cc)
    static constexpr int64_t kHubSyncEveryMs = 5 * 60 * 1000, kHubSyncRetryMs = 60 * 1000;
    bool hub_sync_on = false, hub_sync_busy = false;
    int64_t hub_sync_due = -1;  // -1 = beim nächsten Takt
    static constexpr int64_t kSleepReportMs = 30 * 60 * 1000;  // im Standby nur der Bericht, alle 30 min
    int64_t sleep_report_due = -1;
    void SendReport(bool full);
    void TickHubSync();
    ReportStatus CurrentStatus() const;
    void SetSettingsFromHub(const DeviceSettings& s);
    void SendSnapshot();
    void MoveToHubIfAsked(const std::string& body);
    // Firmware-Updates (ui_hubsync.cc)
    Updater updater;
    std::optional<OtaManifest> ota_offer;
    bool ota_busy = false, ota_installing = false;
    int64_t ota_due = -1;            // -1 = noch nicht geplant
    std::string ota_failed_version;  // nach Fehlschlag nicht von selbst wieder versuchen
    void TickOta();
    void StartUpdate(bool manual);
    void KeyShort(Key k);
    void KeyLong(Key k);
    void Rebuild();  // gleiche Seite neu, Blätterstand bleibt
    void BuildSettings();
    void BuildKeys();
    void BuildAudioTest();
    void BuildEdgeKeys();
    void DiagChanged(uint32_t dirty);
    void BuildSleep();
    void BuildPowerMenu();

    // Takt
    uint32_t pending = 0;
    int64_t now = 0;
    bool ticked = false;
    int64_t last_render = 0;
    int64_t toast_until = 0;
    int64_t idle_since = 0;
    RefreshMode hint = RefreshMode::Quality;

    void Build();
    void RequestFull() { if (planner) planner->RequestFull(); }
    void Apply(uint32_t dirty);

    void BuildStatusBar(lv_obj_t* parent);
    void RefreshStatusBar();
    std::string ModelName() const;

    void BuildConversation();
    void RenderMessages();
    void RenderFollowUps();
    void UpdateTail(bool new_anchor);
    void RenderState();
    void RenderError();
    void UpdatePage();

    void BuildKeyboard();
    void SetKeyboardLayer(int layer, bool shift);
    void KeyPressed(const char* txt);
    void SubmitKeyboard();

    void BuildAssistants();
    void BuildChats();
    void OpenChats();
    void BuildNetwork();
    void BuildDock();
    void BuildSetup();
    lv_obj_t* Header(lv_obj_t* parent, const std::string& title, bool closable = true);
};

// Gedithertes Bild für LVGL (L8); lebt, solange ein lv_image darauf zeigt
struct ImgBuf {
    lv_image_dsc_t dsc{};
    std::vector<uint8_t> px;
};

using ImageHook = std::function<void(lv_obj_t* holder, const std::string& url, const std::string& alt)>;
lv_obj_t* RenderMarkdown(lv_obj_t* parent, const std::string& md, const ImageHook& image = {});
// Vorlesetext aus Markdown (ui_reader.cc): ohne Code, Bilder, Linien
std::string SpeakableText(const std::vector<MdBlock>& blocks, size_t first);
std::string SpeakableText(const std::string& md);

}  // namespace owui::ui
