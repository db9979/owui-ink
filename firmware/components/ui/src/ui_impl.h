// SPDX-License-Identifier: MIT
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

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
    std::vector<MsgView> msg_views;
    lv_obj_t* followups = nullptr;
    lv_obj_t* tail = nullptr;   // Leerraum am Ende, damit eine neue Frage oben auf der Seite stehen kann
    int anchor_idx = -1;        // Ansicht der aktuellen Frage
    bool follow_anchor = false; // Seite bleibt an der Frage, bis selbst geblättert wird
    lv_obj_t* strip = nullptr;
    lv_obj_t* strip_label = nullptr;
    lv_obj_t* strip_stop = nullptr;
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
    };
    std::vector<ImgView> img_views;
    std::map<std::string, std::weak_ptr<struct ImgBuf>> img_bufs;
    std::string viewer_url;
    int viewer_return_scroll = -1;
    void AddImage(lv_obj_t* holder, const std::string& url, const std::string& alt, int max_w = 0, int max_h = 0,
                  bool caption = false);
    void FillImage(ImgView& v);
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

    // Lesemodus
    std::string reader_msg;          // id der Antwort
    int reader_return_scroll = -1;
    lv_obj_t* reader_col = nullptr;  // Blöcke des Texts (ein Kind je Markdown-Block)
    lv_obj_t* reader_bar = nullptr;  // Leiste: Schrift, Vorlesen, Schließen
    lv_obj_t* reader_speak = nullptr;  // Knopf Vorlesen/Stoppen
    int reader_jump = 0;             // nach dem Aufbau auf diese Seite springen
    void OpenReader(const std::string& msg_id);
    void BuildReader();
    void CloseReader();
    void SaveBookmark();
    void ReaderTurn(bool fwd);
    void ReaderReadAloud();
    void UpdateReaderSpeak();
    static constexpr size_t kReaderMinChars = 1200;  // ab hier steht „Lesen ›“ unter der Antwort

    // Notizen und E-Book-Bibliothek
    void BuildNotes();
    void BuildLibrary();

    // Listen
    Pager list;

    // Geräteeinstellungen, Licht, Standby
    DeviceSettings ds;
    PowerPolicy power{ds};
    int hw_light = -1, hw_warmth = -1, hw_volume = -1;
    Screen sleep_return = Screen::Conversation;
    bool soft_build = false;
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
    void KeyShort(Key k);
    void KeyLong(Key k);
    void Rebuild();  // gleiche Seite neu, Blätterstand bleibt
    void BuildSettings();
    void BuildKeys();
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

}  // namespace owui::ui
