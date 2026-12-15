// SPDX-License-Identifier: MIT
// Werkstatt: Aufträge an den lokalen Coding-Agenten. Alles läuft über den Hub (/api/werkstatt/*), der den Dienst
// im Docker-Netz erreicht. Die offene Aufgabe wird live mitgelesen (SSE wie beim Relay); bei jedem Ereignis holt
// das Gerät die Details neu – so bleibt die Anzeige einfach und immer vollständig.
#include <memory>

#include "owui/app_controller.h"

namespace owui {
namespace {
constexpr int64_t kCheckEveryMs = 10 * 60 * 1000;
constexpr int64_t kEventsRetryMs = 3000;
constexpr size_t kMaxJson = 256u << 10;
}  // namespace

void AppController::CheckWorkshop() {
    if (!has_hub() || ws_check_req_) return;
    ws_check_due_ = now_ + kCheckEveryMs;
    FetchReq(HubRequest("GET", "/api/werkstatt/status"), 1u << 12,
             [this](const HttpHead& h, HttpError e, std::string&) {
                 if (e != HttpError::None) {  // Netzproblem: Stand behalten, bald erneut
                     ws_check_due_ = now_ + 30000;
                     return;
                 }
                 bool avail = h.status == 200 && IsJsonContentType(h.content_type);
                 if (avail != ws_available_) {
                     ws_available_ = avail;
                     Notify(kDirtyWorkshop);
                 }
                 // Liste still mitladen: Zähler auf der Startkachel (bereit / Plan wartet)
                 if (avail && !ws_list_req_ && ws_open_id_.empty()) LoadWorkshop(true);
             }, &ws_check_req_);
}

void AppController::LoadWorkshop(bool quiet) {
    if (!has_hub()) return;
    if (ws_list_req_) p_.http.Cancel(ws_list_req_);
    ws_list_req_ = 0;
    FetchReq(HubRequest("GET", "/api/werkstatt/tasks?limit=30"), kMaxJson,
             [this, quiet](const HttpHead& h, HttpError e, std::string& resp) {
                 if (e == HttpError::None && h.status == 404) {
                     ws_available_ = false;
                 } else if (auto l = e == HttpError::None && h.status == 200 ? ParseWorkshopList(resp) : std::nullopt) {
                     ws_available_ = true;
                     ws_tasks_ = std::move(l->tasks);
                     ws_preview_ = std::move(l->preview);
                 } else if (!quiet) {
                     SetNotice(Tr(StrId::WsActionFailed));
                 }
                 Notify(kDirtyWorkshop);
             }, &ws_list_req_);
    if (!quiet) Notify(kDirtyWorkshop);
}

void AppController::OpenWorkshopTask(const std::string& id) {
    if (ws_open_id_ != id) ws_task_.reset();
    ws_open_id_ = id;
    FetchWorkshopTask();
    StartWorkshopEvents();
    Notify(kDirtyWorkshop);
}

void AppController::CloseWorkshopTask() {
    for (uint32_t* r : {&ws_task_req_, &ws_events_req_})
        if (*r) { p_.http.Cancel(*r); *r = 0; }
    ws_open_id_.clear();
    ws_task_.reset();
    ws_refetch_ = false;
    ws_events_due_ = -1;
}

void AppController::FetchWorkshopTask() {
    if (ws_open_id_.empty()) return;
    if (ws_task_req_) {  // läuft schon: danach noch einmal
        ws_refetch_ = true;
        return;
    }
    std::string id = ws_open_id_;
    FetchReq(HubRequest("GET", "/api/werkstatt/tasks/" + UrlEncode(id) + "?log=40"), kMaxJson,
             [this, id](const HttpHead& h, HttpError e, std::string& resp) {
                 if (id != ws_open_id_) return;
                 if (auto d = e == HttpError::None && h.status == 200 ? ParseWorkshopDetail(resp) : std::nullopt) {
                     // Liste mitziehen, damit sie beim Zurückgehen stimmt
                     for (auto& t : ws_tasks_)
                         if (t.id == d->id) t = static_cast<const WorkshopTask&>(*d);
                     if (d->preview) ws_preview_ = d->id;
                     ws_task_ = std::move(d);
                 }
                 Notify(kDirtyWorkshop);
                 if (ws_refetch_) {
                     ws_refetch_ = false;
                     FetchWorkshopTask();
                 }
             }, &ws_task_req_);
}

void AppController::StartWorkshopEvents() {
    if (ws_events_req_) { p_.http.Cancel(ws_events_req_); ws_events_req_ = 0; }
    ws_events_due_ = -1;
    if (ws_open_id_.empty()) return;
    HttpRequest req = HubRequest("GET", "/api/werkstatt/tasks/" + UrlEncode(ws_open_id_) + "/events");
    req.headers.emplace_back("Accept", "text/event-stream");
    ws_sse_.Reset();
    ws_events_head_ = {};
    std::string id = ws_open_id_;
    auto finished = std::make_shared<bool>(false);
    uint32_t rid = Send(std::move(req),
        {[this](const HttpHead& h) { ws_events_head_ = h; },
         [this, id](std::string_view d) {
             if (id == ws_open_id_ && ws_events_head_.status == 200) ws_sse_.Feed(d);
         },
         [this, id, finished](HttpError) {
             *finished = true;
             ws_events_req_ = 0;
             if (id != ws_open_id_) return;
             // Verbindung weg (Hub-Neustart, Funkloch): solange die Aufgabe läuft, neu verbinden
             if (!ws_task_ || ws_task_->running()) ws_events_due_ = now_ + kEventsRetryMs;
         }});
    if (!*finished) ws_events_req_ = rid;
}

void AppController::OnWorkshopEvent(const SseEvent& e) {
    if (e.event != "task" && e.event != "line") return;
    FetchWorkshopTask();
}

void AppController::WorkshopPost(const std::string& path, std::string body) {
    if (!has_hub() || ws_action_req_) return;
    HttpRequest req = HubRequest("POST", path);
    req.headers.emplace_back("Content-Type", "application/json");
    req.body = std::move(body);
    FetchReq(std::move(req), kMaxJson, [this](const HttpHead& h, HttpError e, std::string& resp) {
        auto d = e == HttpError::None && h.status == 200 ? ParseWorkshopDetail(resp) : std::nullopt;
        if (!d) {
            SetNotice(Tr(StrId::WsActionFailed));
            Notify(kDirtyWorkshop);
            return;
        }
        bool known = false;
        for (auto& t : ws_tasks_)
            if (t.id == d->id) { t = static_cast<const WorkshopTask&>(*d); known = true; }
        if (!known) {
            ws_tasks_.insert(ws_tasks_.begin(), static_cast<const WorkshopTask&>(*d));
            if (d->kind != "revert") SetNotice(Tr(StrId::WsSent));
        }
        std::string id = d->id;
        if (id != ws_open_id_) {  // neue Aufgabe (Auftrag, Zurücknehmen): gleich öffnen
            ws_task_ = std::move(d);
            ws_open_id_ = id;
            StartWorkshopEvents();
        } else {
            ws_task_ = std::move(d);
            if (!ws_events_req_) StartWorkshopEvents();
        }
        Notify(kDirtyWorkshop);
    }, &ws_action_req_);
    Notify(kDirtyWorkshop);
}

void AppController::WorkshopSubmit(std::string text, bool plan) {
    while (!text.empty() && (text.back() == ' ' || text.back() == '\n')) text.pop_back();
    if (text.size() < 3) return;
    WorkshopPost("/api/werkstatt/tasks", WorkshopTextBody(text, plan));
}

void AppController::WorkshopReply(std::string text) {
    if (ws_open_id_.empty() || text.empty()) return;
    WorkshopPost("/api/werkstatt/tasks/" + UrlEncode(ws_open_id_) + "/message", WorkshopTextBody(text));
}

void AppController::WorkshopAction(const std::string& action) {
    if (ws_open_id_.empty()) return;
    if (action == "revert") {
        WorkshopPost("/api/werkstatt/revert/" + UrlEncode(ws_open_id_), "{}");
        return;
    }
    if (action != "accept" && action != "approve" && action != "discard" && action != "abort") return;
    WorkshopPost("/api/werkstatt/tasks/" + UrlEncode(ws_open_id_) + "/" + action, "{}");
    if (action == "accept") SetNotice(Tr(StrId::WsAccepting));
    if (action == "approve") SetNotice(Tr(StrId::WsApproving));
}

int AppController::workshop_attention() const {
    int n = 0;
    for (const auto& t : ws_tasks_) n += t.state == "bereit" || t.state == "geplant";
    return n;
}

std::string AppController::WorkshopPreviewUrl() const {
    std::string base = cfg_.hub_url;
    while (!base.empty() && base.back() == '/') base.pop_back();
    return base.empty() ? std::string() : base + "/vorschau/";
}

void AppController::TickWorkshop(int64_t now_ms) {
    if (!has_hub()) return;
    if (ws_check_due_ < 0 || now_ms >= ws_check_due_) CheckWorkshop();
    if (ws_events_due_ >= 0 && now_ms >= ws_events_due_ && !ws_open_id_.empty()) StartWorkshopEvents();
}

}  // namespace owui
