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
        inbox_offline_ = 0;
        cache_->Put(CacheKind::Lists, "inbox/" + AccountKey(), resp, p_.system.UnixSeconds());
        ApplyInboxOps();  // offline Erledigtes kennt der Hub noch nicht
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
        if (link_ == NetLink::None) {  // ohne Netz: merken, beim nächsten Netz nachreichen
            inbox_ops_.push_back({'r', id, {}});
            SaveInboxOps();
            return;
        }
        // Der Hub zählt rev hoch; die nächste Abfrage holt den Stand (auch für andere Geräte)
        FetchReq(HubRequest("POST", "/api/device/inbox/" + UrlEncode(id) + "/read"), 1u << 12,
                 [this, id](const HttpHead& h, HttpError e, std::string&) {
                     if (!IsOfflineError(h.status, e)) return;
                     inbox_ops_.push_back({'r', id, {}});
                     SaveInboxOps();
                 });
        return;
    }
}

void AppController::ReplyInbox(const std::string& id, std::string text) {
    const InboxItem* item = inbox_item(id);
    if (!has_hub() || inbox_reply_req_ || !item || !item->CanReply() || text.empty()) return;
    auto later = [this, id](std::string t) {
        // ohne Netz: Antwort merken (NVS), geht beim nächsten Netz raus; gilt schon jetzt als gelesen
        inbox_ops_.push_back({'a', id, std::move(t)});
        SaveInboxOps();
        ApplyInboxOps();
        SetNotice(Tr(StrId::InboxReplyLater));
        Notify(kDirtyInbox);
    };
    if (link_ == NetLink::None) {
        later(std::move(text));
        return;
    }
    HttpRequest req = HubRequest("POST", "/api/device/inbox/" + UrlEncode(id) + "/reply");
    req.headers.emplace_back("Content-Type", "application/json");
    req.body = WorkshopTextBody(text);  // {"text": "…"}
    FetchReq(std::move(req), 1u << 14, [this, id, later, text](const HttpHead& h, HttpError e, std::string& resp) {
        if (IsOfflineError(h.status, e)) {
            later(text);
        } else if (e == HttpError::None && h.status == 200) {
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

namespace {
// Offline erledigte Mitteilungen (NVS „inbox_ops“): je Zeile „r<TAB>id“ oder „a<TAB>id<TAB>Text“ (maskiert)
std::string EscapeOp(std::string_view t) {
    std::string o;
    for (char c : t) {
        if (c == '\\') o += "\\\\";
        else if (c == '\n') o += "\\n";
        else if (c == '\t') o += "\\t";
        else o += c;
    }
    return o;
}
std::string UnescapeOp(std::string_view t) {
    std::string o;
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] == '\\' && i + 1 < t.size()) {
            char n = t[++i];
            o += n == 'n' ? '\n' : n == 't' ? '\t' : n;
        } else {
            o += t[i];
        }
    }
    return o;
}
constexpr size_t kMaxInboxOps = 30;
}  // namespace

void AppController::SaveInboxOps() {
    if (inbox_ops_.size() > kMaxInboxOps) inbox_ops_.erase(inbox_ops_.begin(), inbox_ops_.end() - kMaxInboxOps);
    std::string out;
    for (const InboxOp& o : inbox_ops_) {
        out += o.kind;
        out += '\t';
        out += EscapeOp(o.id);
        if (o.kind == 'a') {
            out += '\t';
            out += EscapeOp(o.text.size() > 4000 ? o.text.substr(0, 4000) : o.text);
        }
        out += '\n';
    }
    p_.storage.Set("inbox_ops", out);
}

void AppController::LoadInboxOps() {
    inbox_ops_.clear();
    std::string s = p_.storage.Get("inbox_ops", "");
    size_t a = 0;
    while (a < s.size()) {
        size_t e = s.find('\n', a);
        if (e == std::string::npos) e = s.size();
        std::string_view l(s.data() + a, e - a);
        a = e + 1;
        if (l.size() < 3 || l[1] != '\t' || (l[0] != 'r' && l[0] != 'a')) continue;
        InboxOp op;
        op.kind = l[0];
        l.remove_prefix(2);
        size_t tab = l.find('\t');
        op.id = UnescapeOp(l.substr(0, tab));
        if (tab != std::string_view::npos) op.text = UnescapeOp(l.substr(tab + 1));
        if (!op.id.empty() && (op.kind == 'r' || !op.text.empty())) inbox_ops_.push_back(std::move(op));
    }
}

void AppController::ApplyInboxOps() {
    bool changed = false;
    for (const InboxOp& o : inbox_ops_)
        for (InboxItem& i : inbox_.items)
            if (i.id == o.id && !i.read) {
                i.read = true;
                if (inbox_.unread > 0) --inbox_.unread;
                changed = true;
            }
    if (changed) Notify(kDirtyInbox);
}

void AppController::FlushInboxOps() {
    if (inbox_ops_req_ || inbox_ops_.empty() || !has_hub() || link_ == NetLink::None) return;
    InboxOp op = inbox_ops_.front();
    HttpRequest req = HubRequest("POST", "/api/device/inbox/" + UrlEncode(op.id) + (op.kind == 'a' ? "/reply" : "/read"));
    if (op.kind == 'a') {
        req.headers.emplace_back("Content-Type", "application/json");
        req.body = WorkshopTextBody(op.text);
    }
    inbox_ops_req_ = true;
    FetchReq(std::move(req), 1u << 14, [this, op](const HttpHead& h, HttpError e, std::string&) {
        inbox_ops_req_ = false;
        if (IsOfflineError(h.status, e)) return;  // weiter offline: beim nächsten Netz erneut
        // erledigt oder vom Hub abgelehnt (Mitteilung weg): nicht endlos wiederholen
        if (!inbox_ops_.empty() && inbox_ops_.front().id == op.id && inbox_ops_.front().kind == op.kind)
            inbox_ops_.erase(inbox_ops_.begin());
        SaveInboxOps();
        if (op.kind == 'a' && h.status == 200) SetNotice(Tr(StrId::InboxReplySent));
        FlushInboxOps();
    });
}

}  // namespace owui
