// SPDX-License-Identifier: MIT
// Bilder aus Antworten: laden, dekodieren, Speicherbudget. Teil von AppController (aus app_controller.cc ausgelagert).
#include "owui/app_controller.h"
#include "owui/hub_sync.h"
#include "owui/markdown_blocks.h"
#include "owui/markdown_media.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace owui {

// ---------------------------------------------------------------- Bilder

namespace {
constexpr int kMaxParallelImages = 2;
constexpr size_t kImageCacheBytes = 6u << 20;  // PSRAM-Budget für dekodierte Bilder
}  // namespace

const ImageSlot* AppController::RequestImage(const std::string& url) {
    auto it = images_.find(url);
    if (it != images_.end()) {
        it->second.used = p_.system.NowMs();
        return &it->second;
    }
    ImageSlot& slot = images_[url];
    slot.used = p_.system.NowMs();
    if (url.rfind("data:", 0) == 0) {  // eingebettet: sofort dekodieren, kein Netz
        auto img = DecodeImage(DecodeDataUri(url), kImageMaxW, kImageMaxH, &slot.error);
        slot.state = img ? ImageSlot::State::Ready : ImageSlot::State::Failed;
        if (img) slot.img = std::move(*img);
        EvictImages();
        auto f = images_.find(url);
        return f == images_.end() ? nullptr : &f->second;
    }
    if (!policy_.prefetch_images) {  // Datensparmodus: erst auf Wunsch laden
        slot.state = ImageSlot::State::Deferred;
        return &slot;
    }
    slot.queued = true;
    image_queue_.push_back(url);
    PumpImages();
    return &images_[url];
}

void AppController::LoadImageNow(const std::string& url) {
    if (url.rfind("data:", 0) == 0) { RequestImage(url); return; }
    ImageSlot& s = images_[url];
    if (s.state == ImageSlot::State::Ready || (s.state == ImageSlot::State::Loading && (s.req || s.queued))) return;
    s.user_requested = true;
    s.state = ImageSlot::State::Loading;
    s.error = ImageError::None;
    s.used = p_.system.NowMs();
    if (!s.queued) { s.queued = true; image_queue_.push_back(url); }
    PumpImages();
    Notify(kDirtyImages);
}

std::vector<UiMessage::Image> AppController::TakeEmbedImages(const std::string& msg_id,
                                                             const std::vector<EmbedImage>& in) {
    std::vector<UiMessage::Image> out;
    for (size_t i = 0; i < in.size(); ++i) {
        const EmbedImage& e = in[i];
        if (e.src.rfind("data:", 0) != 0) {  // Adresse: normal laden
            out.push_back({e.src, e.alt});
            continue;
        }
        std::string key = "embed:" + msg_id + ":" + std::to_string(i);
        if (!images_.count(key)) {
            ImageSlot& s = images_[key];
            s.pinned = true;
            s.used = p_.system.NowMs();
            auto img = DecodeImage(DecodeDataUri(e.src), kImageMaxW, kImageMaxH, &s.error);
            s.state = img ? ImageSlot::State::Ready : ImageSlot::State::Failed;
            if (img) s.img = std::move(*img);
        }
        out.push_back({key, e.alt});
    }
    return out;
}

void AppController::DropPinnedImages() {
    for (auto it = images_.begin(); it != images_.end();) it = it->second.pinned ? images_.erase(it) : std::next(it);
}

void AppController::PumpImages() {
    while (images_loading_ < kMaxParallelImages && !image_queue_.empty()) {
        std::string url = std::move(image_queue_.front());
        image_queue_.pop_front();
        auto it = images_.find(url);
        if (it == images_.end()) continue;
        it->second.queued = false;
        StartImage(url);
    }
}

void AppController::StartImage(const std::string& url) {
    ImageSlot& slot = images_[url];
    HttpRequest r;
    if (url.rfind("hub:/", 0) == 0) {  // Bild vom Hub (Buchseiten, Abbildungen): Hub-Adresse und -Anmeldung
        if (cfg_.hub_url.empty()) {
            slot.state = ImageSlot::State::Failed;
            slot.error = ImageError::Unsupported;
            return;
        }
        r = HubRequest("GET", url.substr(4));
    } else {
        std::string base = urls_.Current(link_);
        std::string abs = ResolveUrl(base, url);
        if (abs.empty()) {
            slot.state = ImageSlot::State::Failed;
            slot.error = ImageError::Unsupported;
            return;
        }
        r.method = "GET";
        r.url = abs;
        if (IsSameOrigin(base, abs)) r.headers.emplace_back("Authorization", "Bearer " + cfg_.api_key);  // nie an fremde Hosts
    }
    r.headers.emplace_back("Accept", "image/png,image/jpeg,image/gif,image/*;q=0.8");
    slot.state = ImageSlot::State::Loading;
    ++images_loading_;
    auto head = std::make_shared<HttpHead>();
    auto body = std::make_shared<std::string>();
    auto overflow = std::make_shared<bool>(false);
    size_t cap = slot.user_requested ? std::max<size_t>(policy_.max_image_bytes, 4u << 20) : policy_.max_image_bytes;
    slot.req = Send(std::move(r),
        {[head](const HttpHead& h) { *head = h; },
         [body, overflow, cap](std::string_view d) {
             if (body->size() + d.size() > cap) { *overflow = true; return; }
             body->append(d);
         },
         [this, url, head, body, overflow](HttpError e) {
             --images_loading_;
             auto it = images_.find(url);
             if (it != images_.end()) {
                 ImageSlot& s = it->second;
                 s.req = 0;
                 if (*overflow) {
                     s.state = ImageSlot::State::Failed;
                     s.error = ImageError::TooLarge;
                 } else if (e != HttpError::None || head->status != 200) {
                     s.state = ImageSlot::State::Failed;
                     s.error = ImageError::Corrupt;
                 } else if (auto img = DecodeImage(*body, kImageMaxW, kImageMaxH, &s.error)) {
                     s.img = std::move(*img);
                     s.state = ImageSlot::State::Ready;
                 } else {
                     s.state = ImageSlot::State::Failed;
                 }
                 body->clear();
                 body->shrink_to_fit();
                 EvictImages();
                 Notify(kDirtyImages);
             }
             PumpImages();
         }});
}

void AppController::EvictImages() {
    for (;;) {
        size_t total = 0;
        for (auto& [u, s] : images_) total += s.img.bytes();
        if (total <= kImageCacheBytes) return;
        auto victim = images_.end();
        for (auto it = images_.begin(); it != images_.end(); ++it)
            if (it->second.state == ImageSlot::State::Ready && !it->second.pinned && (victim == images_.end() || it->second.used < victim->second.used))
                victim = it;
        if (victim == images_.end()) return;
        images_.erase(victim);  // wird bei Bedarf neu geladen
    }
}

void AppController::MergeChats() {
    chats_.clear();
    if (chat_query_.empty()) {
        for (const auto& c : pinned_) chats_.push_back(c);
    }
    for (const auto& c : recent_) {
        bool pinned = false;
        for (const auto& p : pinned_) pinned = pinned || p.id == c.id;
        if (pinned && chat_query_.empty()) continue;  // ältere OpenWebUI: angepinnte stehen auch in der Liste
        chats_.push_back(c);
        chats_.back().pinned = chats_.back().pinned || pinned;
    }
}

void AppController::LoadChats(bool more, bool quiet) {
    if (chats_req_) return;
    if (!more) chats_page_ = 0;
    int page = chats_page_ + 1;
    if (!more && chat_query_.empty() && !pinned_req_) {
        // angepinnte Chats parallel; fehlt der Endpunkt (ältere OpenWebUI), bleibt die Liste ohne
        auto head = std::make_shared<HttpHead>();
        auto resp = std::make_shared<std::string>();
        pinned_req_ = Send(MakeRequest("GET", "/api/v1/chats/pinned"),
            {[head](const HttpHead& h) { *head = h; },
             [resp](std::string_view d) { if (resp->size() < (1u << 20)) resp->append(d); },
             [this, head, resp](HttpError e) {
                 pinned_req_ = 0;
                 std::string key = "pinned/" + AccountKey();
                 if (e != HttpError::None || head->status != 200 || !IsJsonContentType(head->content_type)) {
                     std::string raw;
                     if (!IsOfflineError(head->status, e) || !cache_->Get(CacheKind::Lists, key, raw)) return;
                     *resp = std::move(raw);  // ohne Netz: gespeicherter Stand
                 } else {
                     cache_->Put(CacheKind::Lists, key, *resp, p_.system.UnixSeconds());
                 }
                 pinned_ = ParseChatList(*resp);
                 for (auto& c : pinned_) c.pinned = true;
                 MergeChats();
                 Notify(kDirtyChats);
             }});
    }
    std::string path = chat_query_.empty()
        ? "/api/v1/chats/?page=" + std::to_string(page)
        : "/api/v1/chats/search?text=" + UrlEncode(chat_query_) + "&page=" + std::to_string(page);
    auto head = std::make_shared<HttpHead>();
    auto resp = std::make_shared<std::string>();
    chats_req_ = Send(MakeRequest("GET", path),
        {[head](const HttpHead& h) { *head = h; },
         [resp](std::string_view d) { if (resp->size() < (1u << 20)) resp->append(d); },
         [this, head, resp, more, page, quiet](HttpError e) {
             chats_req_ = 0;
             bool first = !more && chat_query_.empty();
             std::string key = "chats/" + AccountKey();
             int64_t saved = 0;
             if (e != HttpError::None || head->status != 200 || !IsJsonContentType(head->content_type)) {
                 std::string raw;
                 if (first && IsOfflineError(head->status, e) && cache_->Get(CacheKind::Lists, key, raw, &saved)) {
                     *resp = std::move(raw);  // ohne Netz: letzte gespeicherte Liste
                     if (!quiet) NoticeOffline(saved);
                 } else {
                     if (!quiet) HandleHttpFailure(head->status, e, *resp, StrId::RequestFailed);
                     Notify(kDirtyChats);
                     return;
                 }
             } else if (first) {
                 cache_->Put(CacheKind::Lists, key, *resp, p_.system.UnixSeconds());
             }
             if (first || saved) chats_offline_ = saved;
             auto list = ParseChatList(*resp);
             if (!more) recent_.clear();
             // Suche: OpenWebUI liefert 60 je Seite; weniger heißt, das war alles
             chats_more_ = saved ? false : chat_query_.empty() ? !list.empty() : list.size() >= 60;
             chats_page_ = page;
             for (auto& c : list) recent_.push_back(std::move(c));
             MergeChats();
             Notify(kDirtyChats);
         }});
    Notify(kDirtyChats);
}

void AppController::SearchChats(std::string query) {
    size_t a = query.find_first_not_of(" \t\n");
    size_t b = query.find_last_not_of(" \t\n");
    query = a == std::string::npos ? std::string() : query.substr(a, b - a + 1);
    if (query.size() > 200) query.resize(200);
    if (chats_req_) {
        p_.http.Cancel(chats_req_);
        chats_req_ = 0;
    }
    chat_query_ = std::move(query);
    recent_.clear();
    chats_more_ = false;
    MergeChats();
    LoadChats();
}

void AppController::TogglePinChat(const std::string& id) {
    auto head = std::make_shared<HttpHead>();
    auto resp = std::make_shared<std::string>();
    Send(MakeRequest("POST", "/api/v1/chats/" + id + "/pin"),
        {[head](const HttpHead& h) { *head = h; },
         [resp](std::string_view d) { if (resp->size() < (1u << 16)) resp->append(d); },
         [this, head, resp, id](HttpError e) {
             if (e != HttpError::None || head->status != 200) {
                 HandleHttpFailure(head->status, e, *resp, StrId::RequestFailed);
                 return;
             }
             // Antwort: der Chat mit neuem "pinned"; ohne Feld einfach umschalten
             const ChatSummary* cur = nullptr;
             for (const auto& c : chats_) if (c.id == id) cur = &c;
             bool now_pinned = cur ? !cur->pinned : true;
             if (resp->find("\"pinned\":true") != std::string::npos) now_pinned = true;
             else if (resp->find("\"pinned\":false") != std::string::npos) now_pinned = false;
             ChatSummary entry = cur ? *cur : ChatSummary{id, "", 0, false};
             entry.pinned = now_pinned;
             pinned_.erase(std::remove_if(pinned_.begin(), pinned_.end(), [&](const ChatSummary& c) { return c.id == id; }),
                           pinned_.end());
             for (auto& c : recent_) if (c.id == id) c.pinned = now_pinned;
             if (now_pinned) {
                 pinned_.insert(pinned_.begin(), entry);
             } else {
                 // OpenWebUI listet ihn wieder unter den übrigen (nach Datum)
                 bool listed = false;
                 for (const auto& c : recent_) listed = listed || c.id == id;
                 if (!listed) {
                     auto pos = std::find_if(recent_.begin(), recent_.end(),
                                             [&](const ChatSummary& c) { return c.updated_at < entry.updated_at; });
                     recent_.insert(pos, entry);
                 }
             }
             MergeChats();
             Notify(kDirtyChats);
         }});
}

void AppController::DeleteChat(const std::string& id) {
    auto head = std::make_shared<HttpHead>();
    auto resp = std::make_shared<std::string>();
    Send(MakeRequest("DELETE", "/api/v1/chats/" + id),
        {[head](const HttpHead& h) { *head = h; },
         [resp](std::string_view d) { if (resp->size() < (1u << 16)) resp->append(d); },
         [this, head, resp, id](HttpError e) {
             if (e != HttpError::None || head->status != 200) {
                 HandleHttpFailure(head->status, e, *resp, StrId::RequestFailed);
                 return;
             }
             auto gone = [&](const ChatSummary& c) { return c.id == id; };
             pinned_.erase(std::remove_if(pinned_.begin(), pinned_.end(), gone), pinned_.end());
             recent_.erase(std::remove_if(recent_.begin(), recent_.end(), gone), recent_.end());
             MergeChats();
             cache_->Drop(CacheKind::Chat, id);
             if (chat_id_ == id) NewChat();
             Notify(kDirtyChats | kDirtyMessages);
         }});
}
}  // namespace owui
