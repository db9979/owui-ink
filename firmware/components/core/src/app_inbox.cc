// SPDX-License-Identifier: MIT
// Mitteilungen: Was OpenWebUI von sich aus erzeugt (Automationen wie das Morgen-Briefing, Kanalnachrichten,
// Posteingang), sammelt der Hub (hub/app/inbox.py). Das Gerät fragt nur den Hub: wach jede Minute, im Standby
// nach Einstellung. Ohne Änderung antwortet der Hub mit 304 – das kostet kaum Funkzeit.
#include <algorithm>

#include "owui/app_controller.h"
#include "owui/workshop.h"

namespace owui {
namespace {
constexpr int64_t kAwakeEveryMs = 60 * 1000;
constexpr int64_t kRetryMs = 2 * 60 * 1000;
constexpr size_t kMaxInboxJson = 1u << 20;
}  // namespace

void AppController::SetInboxSchedule(bool on, int standby_min) {
    bool changed = on != inbox_on_;
    inbox_on_ = on;
    inbox_standby_min_ = std::max(0, standby_min);
    if (changed && on) inbox_due_ = now_;  // gleich nachsehen
    if (changed && !on) {
        inbox_ = {};
        inbox_known_.clear();
        inbox_news_.clear();
        inbox_loaded_ = false;
        Notify(kDirtyInbox);
    }
}

void AppController::SetStandby(bool standby) {
    if (standby == inbox_standby_) return;
    inbox_standby_ = standby;
    if (!standby) inbox_due_ = now_;  // nach dem Aufwachen sofort nachsehen
    else if (inbox_standby_min_ > 0) inbox_due_ = now_ + static_cast<int64_t>(inbox_standby_min_) * 60000;
}

void AppController::TickInbox(int64_t now_ms) {
    if (!has_hub() || !inbox_on_ || inbox_req_) return;
    if (inbox_standby_ && inbox_standby_min_ <= 0) return;
    if (inbox_due_ >= 0 && now_ms < inbox_due_) return;
    LoadInbox();
}

void AppController::LoadInbox() {
    if (!has_hub() || !inbox_on_ || inbox_req_) return;
    inbox_due_ = now_ + (inbox_standby_ ? static_cast<int64_t>(inbox_standby_min_) * 60000 : kAwakeEveryMs);
    std::string path = "/api/device/inbox";
    if (inbox_loaded_) path += "?since=" + std::to_string(inbox_.rev);
    HttpRequest req = HubRequest("GET", path);
    if (!cfg_.api_key.empty()) req.headers.emplace_back("X-OWUI-Key", cfg_.api_key);  // Mitteilungen dieses Kontos
    FetchReq(std::move(req), kMaxInboxJson, [this](const HttpHead& h, HttpError e, std::string& resp) {
        if (e != HttpError::None || (h.status != 200 && h.status != 304)) {
            inbox_due_ = now_ + std::max<int64_t>(kRetryMs, inbox_due_ - now_);  // still später nochmal
            return;
        }
        if (h.status == 304) return;
        std::optional<InboxFeed> f = ParseInbox(resp);
        if (!f) return;
        for (const InboxItem& i : f->items) {
            bool known = std::find(inbox_known_.begin(), inbox_known_.end(), i.id) != inbox_known_.end();
            if (!known) {
                // Beim ersten Abruf nach dem Start keinen Hinweis: das wäre alter Stand, der Zähler reicht
                if (inbox_loaded_ && !i.read && !f->quiet) inbox_news_.push_back(i.id);
                inbox_known_.push_back(i.id);
            }
        }
        if (inbox_known_.size() > 300) inbox_known_.erase(inbox_known_.begin(), inbox_known_.end() - 200);
        inbox_ = std::move(*f);
        inbox_loaded_ = true;
        Notify(kDirtyInbox);
    }, &inbox_req_);
}

const InboxItem* AppController::inbox_item(const std::string& id) const {
    for (const InboxItem& i : inbox_.items)
        if (i.id == id) return &i;
    return nullptr;
}

std::vector<std::string> AppController::TakeInboxNews() {
    std::vector<std::string> out;
    for (const std::string& id : inbox_news_)
        if (const InboxItem* i = inbox_item(id); i && !i->read) out.push_back(id);
    inbox_news_.clear();
    std::reverse(out.begin(), out.end());  // neueste zuerst
    return out;
}

void AppController::MarkInboxRead(const std::string& id) {
    for (InboxItem& i : inbox_.items) {
        if (i.id != id || i.read) continue;
        i.read = true;
        if (inbox_.unread > 0) --inbox_.unread;
        Notify(kDirtyInbox);
        if (!has_hub()) return;
        // Der Hub zählt rev hoch; die nächste Abfrage holt den Stand (auch für andere Geräte)
        FetchReq(HubRequest("POST", "/api/device/inbox/" + UrlEncode(id) + "/read"), 1u << 12,
                 [](const HttpHead&, HttpError, std::string&) {});
        return;
    }
}

void AppController::ReplyInbox(const std::string& id, std::string text) {
    const InboxItem* item = inbox_item(id);
    if (!has_hub() || inbox_reply_req_ || !item || !item->CanReply() || text.empty()) return;
    HttpRequest req = HubRequest("POST", "/api/device/inbox/" + UrlEncode(id) + "/reply");
    req.headers.emplace_back("Content-Type", "application/json");
    req.body = WorkshopTextBody(text);  // {"text": "…"}
    FetchReq(std::move(req), 1u << 14, [this, id](const HttpHead& h, HttpError e, std::string& resp) {
        if (e == HttpError::None && h.status == 200) {
            for (InboxItem& i : inbox_.items)
                if (i.id == id && !i.read) { i.read = true; if (inbox_.unread > 0) --inbox_.unread; }
            SetNotice(Tr(StrId::InboxReplySent));
            Notify(kDirtyInbox);
        } else {
            HandleHttpFailure(h.status, e, resp, StrId::InboxReplyFailed);
        }
    }, &inbox_reply_req_);
    Notify(kDirtyInbox);
}

}  // namespace owui
