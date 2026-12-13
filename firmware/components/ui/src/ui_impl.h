// SPDX-License-Identifier: MIT
#pragma once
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

    // Tastatur
    lv_obj_t* ta = nullptr;
    lv_obj_t* kb = nullptr;
    int kb_layer = 0;   // 0 Buchstaben, 1 Zahlen
    bool shift = false;
    std::vector<std::string> kb_text;
    std::vector<const char*> kb_map;
    std::string kb_draft;

    // Listen
    Pager list;

    // Takt
    uint32_t pending = 0;
    int64_t now = 0;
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
    lv_obj_t* Header(lv_obj_t* parent, const std::string& title);
};

lv_obj_t* RenderMarkdown(lv_obj_t* parent, const std::string& md);

}  // namespace owui::ui
