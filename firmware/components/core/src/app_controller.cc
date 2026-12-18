// SPDX-License-Identifier: MIT
#include "owui/app_controller.h"
#include "owui/hub_sync.h"
#include "owui/markdown_blocks.h"
#include "owui/markdown_media.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace owui {
namespace {

constexpr size_t kMaxTtsInFlight = 2;      // Satz n+1 wird schon synthetisiert, während n spielt
constexpr size_t kMinWavBytes = 44 + 16000 * 2 * 3 / 10;  // < 0,3 s Aufnahme = versehentlich
constexpr size_t kMaxErrorBody = 4096;
constexpr size_t kTitleChars = 48;

bool StartsWith(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }

std::string Truncate(const std::string& s, size_t n) {
    if (s.size() <= n) return s;
    size_t cut = n;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;  // UTF-8 nicht zerschneiden
    size_t space = s.rfind(' ', cut);
    if (space != std::string::npos && space > n / 2) cut = space;
    return s.substr(0, cut) + " …";
}

}  // namespace

std::string BuildMultipartFile(std::string_view boundary, std::string_view field, std::string_view filename,
                               std::string_view content_type, std::string_view data, std::string_view language) {
    std::string b;
    b.reserve(data.size() + 384);
    if (!language.empty()) {
        // Sprache vorgeben: Whisper rät sonst bei kurzen Sätzen oft falsch (und übersetzt dann)
        b.append("--").append(boundary).append("\r\n");
        b.append("Content-Disposition: form-data; name=\"language\"\r\n\r\n").append(language).append("\r\n");
    }
    b.append("--").append(boundary).append("\r\n");
    b.append("Content-Disposition: form-data; name=\"").append(field).append("\"; filename=\"")
        .append(filename).append("\"\r\n");
    b.append("Content-Type: ").append(content_type).append("\r\n\r\n");
    b.append(data);
    b.append("\r\n--").append(boundary).append("--\r\n");
    return b;
}

AppController::AppController(Platform& p, AppConfig cfg)
    : p_(p),
      cfg_(std::move(cfg)),
      fsm_([this](ConvState, ConvState, ConvEvent) { Notify(kDirtyState); }),
      urls_(cfg_.url_primary, cfg_.url_secondary),
      sse_([this](const SseEvent& e) {
          if (!decoder_.HandleData(e.data)) return;  // Kommentare/Unlesbares überspringen
      }),
      splitter_(cfg_.lang == UiLang::De ? Lang::De : Lang::En,
                [this](const std::string& s) { QueueSentence(s); }) {
    SetUiLang(cfg_.lang);
    // zuletzt gewählter Assistent bzw. Standard aus dem Hub (gilt, sobald die Modellliste ihn kennt)
    if (cfg_.model.empty()) cfg_.model = p_.storage.Get("model", "");
    link_state_.wifi_up = true;
    link_ = SelectLink(cfg_.net_mode, link_state_);
    policy_ = MakeTransferPolicy(link_, cfg_.data_saver);
    fsm_.set_speech_enabled(cfg_.speech);
    decoder_.on_delta = [this](std::string_view d) { OnDelta(d); };
    decoder_.on_sources = [this](const std::vector<Source>& s) {
        if (!messages_.empty() && messages_.back().streaming) {
            messages_.back().sources = s;
            Notify(kDirtyMessages);
        }
    };
    decoder_.on_error = [this](std::string_view m) { chat_error_body_ = std::string(m); };
    p_.audio_out.on_idle = [this] { MaybeSpeechDone(); };
    session_id_ = "owui-ink-" + NewId();
    quick_default_ = DefaultQuickActions();
    words_.SetLang(cfg_.lang);
    words_.Load(p_.storage);
    std::string q = p_.storage.Get("quick", "");
    if (!q.empty()) quick_ = ParseQuickActions(q);
    // Offline-Speicher: Gerät SPIFFS, sonst (Tests, WASM) im RAM
    FileStore* fs = p_.files;
    if (!fs) {
        mem_files_ = std::make_unique<MemFileStore>();
        fs = mem_files_.get();
    }
    cache_ = std::make_unique<OfflineCache>(*fs);
    {
        std::string raw;
        int64_t saved = 0;
        if (has_hub() && cache_->Get(CacheKind::Lists, "books", raw, &saved)) {
            books_ = ParseBookList(raw);
            book_folders_ = ParseBookFolders(raw);
            books_offline_ = saved;
        }
        if (has_hub() && cache_->Get(CacheKind::Lists, "inbox/" + AccountKey(), raw, &saved)) {
            if (auto f = ParseInbox(raw)) {
                inbox_ = std::move(*f);
                for (const InboxItem& i : inbox_.items) inbox_known_.push_back(i.id);
                inbox_offline_ = saved;
            }
        }
    }
    LoadInboxOps();
    ApplyInboxOps();
    RestoreQueue();
    reminders_.Parse(p_.storage.Get("reminders", ""));
}

AppController::~AppController() {
    SaveWords(true);
    p_.audio_out.on_idle = nullptr;
    for (uint32_t id : {chat_req_, stt_req_, followup_req_, save_req_, chats_req_, open_req_, ws_list_req_,
                        ws_task_req_, ws_action_req_, ws_events_req_, ws_check_req_, dl_req_})
        if (id) p_.http.Cancel(id);
    for (auto& t : tts_)
        if (t.req && !t.done) p_.http.Cancel(t.req);
}

// ---------------------------------------------------------------- Hilfen

std::string AppController::NewId() {
    // UUID v4 (OpenWebUI erwartet IDs in diesem Format)
    // unsigned statt uint32_t: auf dem ESP32 ist uint32_t ein long (passt nicht zu %x)
    const unsigned r[4] = {unsigned(p_.system.Random()), unsigned(p_.system.Random()),
                           unsigned(p_.system.Random()), unsigned(p_.system.Random())};
    char buf[37];
    std::snprintf(buf, sizeof buf, "%08x-%04x-4%03x-%04x-%04x%08x", r[0], r[1] >> 16, r[1] & 0xFFF,
                  (r[2] >> 16 & 0x3FFF) | 0x8000, r[2] & 0xFFFF, r[3]);
    return buf;
}

int AppController::MonthKey() const {
    std::time_t t = static_cast<std::time_t>(p_.system.UnixSeconds());
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    return (tm.tm_year + 1900) * 100 + tm.tm_mon + 1;
}

HttpRequest AppController::MakeRequest(const char* method, const std::string& path, std::string body,
                                       const char* content_type) {
    HttpRequest r;
    r.method = method;
    r.url = urls_.Current(link_) + path;
    r.headers.emplace_back("Authorization", "Bearer " + cfg_.api_key);
    if (!body.empty()) r.headers.emplace_back("Content-Type", content_type);
    r.body = std::move(body);
    return r;
}

uint32_t AppController::Send(HttpRequest req, HttpHandlers h) {
    // Datenzähler: gesendete und empfangene Bytes (zählt nur über 4G)
    usage_.Add(link_, req.body.size() + req.url.size() + 200, MonthKey());
    auto on_data = std::move(h.on_data);
    h.on_data = [this, on_data](std::string_view d) {
        usage_.Add(link_, d.size(), MonthKey());
        if (on_data) on_data(d);
    };
    auto on_done = std::move(h.on_done);
    h.on_done = [this, on_done](HttpError e) {
        if (e == HttpError::None) urls_.ReportSuccess(link_);
        else if (e == HttpError::Connect || e == HttpError::Timeout) urls_.ReportFailure(link_);
        auto w = usage_.TakeWarning();
        if (w != DataUsage::Warn::None) Notify(kDirtyNet);
        if (on_done) on_done(e);
    };
    return p_.http.Send(std::move(req), std::move(h));
}

bool AppController::CheckNetwork() {
    if (link_ != NetLink::None) return true;
    SetError(StrId::NoNetwork);
    return false;
}

void AppController::SetError(StrId id, std::string detail, bool fatal) {
    error_ = AppError{id, std::move(detail), fatal};
    Notify(kDirtyError);
}

void AppController::DismissError() {
    if (!error_) return;
    error_.reset();
    if (fsm_.state() == ConvState::Error) fsm_.Handle(ConvEvent::Cancel);
    Notify(kDirtyError);
}

void AppController::Retry() {
    if (messages_.empty() || messages_.back().role != "user") return;
    std::string q = messages_.back().text;
    messages_.pop_back();
    error_.reset();
    if (fsm_.state() == ConvState::Error) fsm_.Handle(ConvEvent::Cancel);
    SubmitText(std::move(q));
}

// Ordnet einen fehlgeschlagenen Aufruf einer verständlichen Meldung zu.
void AppController::HandleHttpFailure(int status, HttpError err, const std::string& body, StrId missing_feature) {
    if (err != HttpError::None) {
        SetError(StrId::InstanceUnreachable, err == HttpError::Tls ? "TLS" : "");
        return;
    }
    if (status == 401 || status == 403) {
        SetError(StrId::InvalidApiKey);
        return;
    }
    std::string detail;
    if (auto msg = ParseCompletionText(body, &detail); !msg && detail.empty()) detail = body.substr(0, 200);
    if (status == 404 || status == 501 || status == 503 || (status >= 500 && missing_feature != StrId::RequestFailed)) {
        SetError(missing_feature, detail);
        return;
    }
    SetError(StrId::RequestFailed, std::to_string(status) + (detail.empty() ? "" : ": " + detail));
}

const ModelInfo* AppController::current_model() const {
    for (const auto& m : models_)
        if (m.id == cfg_.model) return &m;
    return nullptr;
}

// ---------------------------------------------------------------- Modelle

void AppController::Start() {
    LoadModels();
    if (!restore_chat_.empty() && !queue_.empty()) OpenChat(restore_chat_);  // Warteschlange gehört dorthin
}

void AppController::LoadModels() {
    if (!CheckNetwork()) return;
    auto body = std::make_shared<std::string>();
    auto head = std::make_shared<HttpHead>();
    Send(MakeRequest("GET", "/api/models"),
         {[head](const HttpHead& h) { *head = h; },
          [body](std::string_view d) { if (body->size() < (8u << 20)) body->append(d); },
          [this, body, head](HttpError e) {
              if (e != HttpError::None || head->status != 200) {
                  HandleHttpFailure(head->status, e, *body, StrId::RequestFailed);
                  return;
              }
              if (!IsJsonContentType(head->content_type)) {
                  SetError(StrId::NotOpenWebUi);  // OpenWebUI liefert für unbekannte Pfade HTML mit 200
                  return;
              }
              models_ = ParseModels(*body);
              if (!models_.empty() && !current_model()) cfg_.model = models_.front().id;
              if (error_ && error_->fatal) error_.reset();
              Notify(kDirtyModels | kDirtyError);
          }});
}

void AppController::SelectModel(const std::string& id) {
    pending_model_.clear();  // eigene Wahl am Gerät geht vor
    if (cfg_.model == id) return;
    cfg_.model = id;
    p_.storage.Set("model", id);
    NewChat();  // neuer Assistent = neues Gespräch (wie in der Weboberfläche)
    Notify(kDirtyModels);
}

// ---------------------------------------------------------------- Gespräch

void AppController::SubmitText(std::string text) {
    while (!text.empty() && (text.back() == ' ' || text.back() == '\n')) text.pop_back();
    if (text.empty() && photo_) text = Tr(StrId::PhotoDefaultQ);  // nur Foto: „Was ist auf dem Foto?“
    if (text.empty()) return;
    if (std::string rest; IsNotePrefix(text, &rest)) {
        SaveNote({}, {}, std::move(rest));
        return;
    }
    // „Erinnere mich in 20 Minuten an …“: am Gerät anlegen, ohne Modell und ohne Netz (nur mit gestellter Uhr)
    if (int64_t now_s = p_.system.UnixSeconds(); ClockValid(now_s)) {
        if (auto r = ParseReminder(text, now_s)) {
            AddReminder(r->at, std::move(r->text));
            return;
        }
    }
    if (fsm_.state() == ConvState::Answering || fsm_.state() == ConvState::Thinking) AbortTurn();
    if (fsm_.state() != ConvState::Idle && fsm_.state() != ConvState::Error) fsm_.Handle(ConvEvent::Cancel);
    if (link_ == NetLink::None && !photo_) {  // ohne Netz: Frage merken, mit dem Netz senden
        QueueQuestion(std::move(text));
        return;
    }
    if (!CheckNetwork()) return;
    DropQueuedPlaceholders();  // Warteschlange bleibt; sie geht nach dieser Frage weiter
    error_.reset();
    turn_start_ = p_.system.NowMs();
    latency_ = {};
    fsm_.Handle(ConvEvent::TextSubmitted);
    StartTurn(std::move(text));
}

void AppController::QueueQuestion(std::string text) {
    if (queue_.size() >= kMaxQueued) queue_.erase(queue_.begin());  // voll: die älteste fällt weg
    DropQueuedPlaceholders();
    queue_.push_back({text, force_web_});
    ShowQueuedPlaceholders();
    SaveQueue();
    SetNotice(Tr(StrId::QuestionQueued));
    Notify(kDirtyMessages | kDirtyState);
}

void AppController::ShowQueuedPlaceholders() {
    DropQueuedPlaceholders();
    for (size_t i = 0; i < queue_.size(); ++i)
        messages_.push_back({i ? kQueuedId + std::to_string(i) : std::string(kQueuedId), "user", queue_[i].text,
                             {}, false, false, {}, {}, {}, 0});
    Notify(kDirtyMessages);
}

namespace {
constexpr size_t kMaxQueuedText = 4096;

// Eine Zeile je Eintrag: \n und \\ maskiert (Text darf Zeilenumbrüche enthalten)
std::string EscapeLine(std::string_view t) {
    std::string o;
    for (char c : t) {
        if (c == '\\') o += "\\\\";
        else if (c == '\n') o += "\\n";
        else if (c == '\t') o += "\\t";
        else o += c;
    }
    return o;
}

std::string UnescapeLine(std::string_view t) {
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

std::vector<std::string_view> SplitLines(std::string_view s) {
    std::vector<std::string_view> out;
    size_t a = 0;
    while (a < s.size()) {
        size_t e = s.find('\n', a);
        if (e == std::string_view::npos) e = s.size();
        out.push_back(s.substr(a, e - a));
        a = e + 1;
    }
    return out;
}
}  // namespace

std::string AppController::SerializeQueue(const std::string& chat, const std::vector<QueuedQuestion>& q) {
    std::string out = "q1\t" + chat + "\n";
    size_t n = 0;
    for (const auto& e : q) {
        if (n++ >= kMaxQueued) break;
        std::string t = e.text.size() > kMaxQueuedText ? Truncate(e.text, kMaxQueuedText) : e.text;
        out += e.web ? "w\t" : "-\t";
        out += EscapeLine(t);
        out += '\n';
    }
    return out;
}

std::vector<AppController::QueuedQuestion> AppController::ParseQueue(std::string_view s, std::string* chat) {
    std::vector<QueuedQuestion> q;
    auto lines = SplitLines(s);
    if (lines.empty() || lines[0].substr(0, 3) != "q1\t") return q;
    if (chat) *chat = std::string(lines[0].substr(3));
    for (size_t i = 1; i < lines.size() && q.size() < kMaxQueued; ++i) {
        std::string_view l = lines[i];
        if (l.size() < 3 || l[1] != '\t' || (l[0] != 'w' && l[0] != '-')) continue;
        std::string t = UnescapeLine(l.substr(2));
        if (!t.empty()) q.push_back({std::move(t), l[0] == 'w'});
    }
    return q;
}

void AppController::SaveQueue() {
    p_.storage.Set("q_queue", queue_.empty() ? "" : SerializeQueue(restore_chat_.empty() ? chat_id_ : restore_chat_, queue_));
}

void AppController::RestoreQueue() {
    std::string chat;
    auto q = ParseQueue(p_.storage.Get("q_queue", ""), &chat);
    if (q.empty()) return;
    queue_ = std::move(q);
    restore_chat_ = chat;  // leer: neuer Chat – Platzhalter gleich zeigen
    if (restore_chat_.empty()) ShowQueuedPlaceholders();
}

void AppController::DropQueuedPlaceholders() {
    size_t before = messages_.size();
    while (!messages_.empty() && IsQueuedId(messages_.back().id)) messages_.pop_back();
    if (messages_.size() != before) Notify(kDirtyMessages);
}

void AppController::DropQueuedQuestion() {
    if (queue_.empty()) return;
    queue_.clear();
    restore_chat_.clear();
    SaveQueue();
    DropQueuedPlaceholders();
    Notify(kDirtyMessages | kDirtyState);
}

void AppController::SendQueuedQuestion() {
    if (queue_.empty() || link_ == NetLink::None || fsm_.state() != ConvState::Idle) return;
    if (!restore_chat_.empty()) {
        // nach einem Neustart: erst den Chat öffnen, zu dem die Fragen gehören
        if (!open_req_ && p_.system.NowMs() >= restore_due_) {
            restore_due_ = p_.system.NowMs() + 30000;
            OpenChat(restore_chat_);
        }
        return;
    }
    QueuedQuestion q = queue_.front();
    queue_.erase(queue_.begin());
    SaveQueue();
    DropQueuedPlaceholders();  // die übrigen stehen bis zu ihrer Reihe nur in der Leiste
    SetNotice(Tr(StrId::QuestionSending));
    Ask(std::move(q.text), q.web);  // still, wie getippt (Vorlesen nach Einstellung)
    Notify(kDirtyState);
}

void AppController::Ask(std::string text, bool force_web) {
    force_web_ = force_web;
    SubmitText(std::move(text));
    force_web_ = false;  // gilt nur für diese eine Frage (StartTurn hat ihn schon übernommen)
}

void AppController::SetQuickActions(std::string_view json) {
    quick_ = ParseQuickActions(json);
    p_.storage.Set("quick", quick_.empty() ? "" : SerializeQuickActions(quick_));
    Notify(kDirtyQuick);
}

void AppController::ChooseFollowUp(size_t index) {
    if (index >= follow_ups_.size()) return;
    std::string q = follow_ups_[index];
    SubmitText(std::move(q));
}

void AppController::ForgetWords(std::string_view hub_json) {
    ForgetRequest r = ParseForgetRequest(hub_json);
    if (r.all) words_.ForgetAll();
    for (const auto& w : r.words) words_.Forget(w);
    SaveWords(true);
}

void AppController::SaveWords(bool force) {
    if (!words_.dirty()) return;
    int64_t t = p_.system.NowMs();
    if (!force && words_saved_ >= 0 && t - words_saved_ < 60000) return;  // Flash schonen
    words_.Save(p_.storage);
    words_saved_ = t;
}

void AppController::StartTurn(std::string text) {
    if (read_aloud_) AbortTurn();  // Vorlesen aus dem Lesemodus endet mit der neuen Frage
    // eigene Wörter für die Tastatur merken (getippt oder gesprochen; keine langen Transkripte)
    if (text.size() <= 400 && turn_display_.empty()) words_.Learn(text);
    SaveWords(false);
    follow_ups_.clear();
    live_status_.clear();
    live_status_done_ = true;
    if (followup_req_) { p_.http.Cancel(followup_req_); followup_req_ = 0; }

    ChatRequestOptions opt;
    opt.model = cfg_.model;
    opt.web_search = cfg_.web_search || force_web_;
    force_web_ = false;
    opt.voice_optimized = cfg_.voice_optimized && cfg_.speech;
    opt.language = cfg_.lang == UiLang::De ? "de" : "en";
    if (const ModelInfo* m = current_model()) opt.tool_ids = m->tool_ids;
    for (const auto& m : messages_)
        if (!m.text.empty()) opt.messages.push_back({m.role, m.sent.empty() ? m.text : m.sent});
    opt.messages.push_back({"user", text});

    std::string user_id = NewId(), assistant_id = NewId();
    std::string body;
    std::optional<HubPhoto> photo;
    if (photo_ && cfg_.native) {  // Foto geht mit dieser Frage mit
        if (const ModelInfo* m = current_model(); m && !m->vision) {
            SetError(StrId::PhotoNoVision, {}, false);
            fsm_.Handle(ConvEvent::Failure);
            return;
        }
        photo = photo_;
    }
    if (cfg_.native) {
        NativeTurn t;
        t.model = cfg_.model;
        t.chat_id = chat_id_;
        t.parent_id = chat_id_.empty() ? std::string() : native_parent_;
        t.user_id = user_id;
        t.assistant_id = assistant_id;
        t.session_id = session_id_;
        t.content = text;
        t.tool_ids = opt.tool_ids;
        t.timestamp = p_.system.UnixSeconds();
        if (photo) t.image = photo->image;
        if (const ModelInfo* m = current_model()) t.features = m->default_features;
        if (opt.web_search && std::find(t.features.begin(), t.features.end(), "web_search") == t.features.end())
            t.features.push_back("web_search");
        body = BuildNativeChatRequest(t);
    } else {
        body = BuildChatRequest(opt);
    }
    StopNative(false);
    native_turn_ = cfg_.native;
    live_msg_id_ = assistant_id;
    poll_failures_ = 0;
    if (turn_display_.empty()) {
        messages_.push_back({user_id, "user", std::move(text), {}, false, false, {}, {}, {}, 0});
    } else {
        messages_.push_back({user_id, "user", std::move(turn_display_), {}, false, false, std::move(text), {}, {}, 0});
        turn_display_.clear();
    }
    if (photo) {  // Vorschau über der Frage; im Hub verwerfen, damit es nicht noch einmal mitgeht
        messages_.back().images.push_back({photo->preview, Tr(StrId::PhotoReady)});
        DropPhoto();
    }
    messages_.push_back({assistant_id, "assistant", "", {}, true, false, {}, {}, {}, 0});
    Notify(kDirtyMessages | kDirtyFollowUps | kDirtyError);

    sse_.Reset();
    decoder_.Reset();
    splitter_.Reset();
    filter_.Reset();
    tts_.clear();
    next_play_ = 0;
    stream_done_ = false;
    speech_this_turn_ = cfg_.speech;
    fsm_.set_speech_enabled(speech_this_turn_);
    chat_head_ = {};
    chat_error_body_.clear();

    auto req = MakeRequest("POST", "/api/chat/completions", std::move(body));
    req.headers.emplace_back("Accept", "text/event-stream");
    chat_req_ = Send(std::move(req),
        {[this](const HttpHead& h) { chat_head_ = h; },
         [this](std::string_view d) {
             if (chat_head_.status == 200 && StartsWith(chat_head_.content_type, "text/event-stream")) sse_.Feed(d);
             else if (chat_error_body_.size() < kMaxErrorBody) chat_error_body_.append(d);
         },
         [this](HttpError e) {
             chat_req_ = 0;
             if (e == HttpError::None && chat_head_.status == 200 &&
                 StartsWith(chat_head_.content_type, "text/event-stream")) {
                 native_turn_ = false;  // ältere Instanz ohne Chat-Verwaltung: Gerät speichert selbst
                 sse_.Finish();
                 OnStreamEnd(chat_error_body_.empty());
                 return;
             }
             if (e == HttpError::None && chat_head_.status == 200 && IsJsonContentType(chat_head_.content_type) &&
                 native_turn_) {
                 // Nativ: OpenWebUI hat den Lauf gestartet → Antwort im Chat mitlesen
                 if (auto id = ParseNativeStart(chat_error_body_)) {
                     chat_error_body_.clear();
                     chat_id_ = *id;
                     poll_due_ = now_;
                     if (has_hub() && cfg_.hub_relay && now_ >= relay_off_until_) StartRelay();
                     else PollLive();
                     return;
                 }
             }
             native_turn_ = false;  // ältere Instanz: normaler Stream bzw. Antwort ohne Lauf
             if (e == HttpError::None && chat_head_.status == 200 && IsJsonContentType(chat_head_.content_type)) {
                 // Fallback: Server antwortet ohne Streaming
                 if (auto t = ParseCompletionText(chat_error_body_)) {
                     chat_error_body_.clear();
                     OnDelta(*t);
                     OnStreamEnd(true);
                     return;
                 }
             }
             if (e == HttpError::None && chat_head_.status == 200 && !chat_head_.content_type.empty() &&
                 !IsJsonContentType(chat_head_.content_type)) {
                 AbortTurn();
                 SetError(StrId::NotOpenWebUi);
                 fsm_.Handle(ConvEvent::Failure);
                 return;
             }
             std::string body = chat_error_body_;
             AbortTurn();
             HandleHttpFailure(chat_head_.status, e, body, StrId::RequestFailed);
             fsm_.Handle(ConvEvent::Failure);
         }});
}

void AppController::OnDelta(std::string_view raw) {
    if (messages_.empty() || !messages_.back().streaming) return;
    // Werkzeugaufrufe als Text, Denkprozess usw. weder zeigen noch vorlesen
    bool was_inside = filter_.inside();
    std::string visible = filter_.Feed(raw);
    if (filter_.inside() != was_inside) Notify(kDirtyState);
    if (visible.empty()) return;
    std::string_view d = visible;
    if (messages_.back().text.empty() && latency_.first_token < 0) {
        latency_.first_token = p_.system.NowMs() - turn_start_;
        fsm_.Handle(ConvEvent::FirstToken);
    }
    messages_.back().text.append(d);
    if (speech_this_turn_) splitter_.Feed(d);
    Notify(kDirtyMessages);
}

void AppController::OnStreamEnd(bool ok) {
    if (messages_.empty()) return;
    UiMessage& a = messages_.back();
    a.streaming = false;
    if (!ok) {
        // Fehler-Ereignis mitten im Stream: Text behalten, Fehler zeigen
        std::string msg = chat_error_body_;
        AbortTurn();
        SetError(StrId::RequestFailed, msg);
        fsm_.Handle(ConvEvent::Failure);
        return;
    }
    if (std::string rest = filter_.Finish(); !rest.empty()) {
        a.text += rest;
        if (speech_this_turn_) splitter_.Feed(rest);
    }
    if (speech_this_turn_) splitter_.Flush();
    stream_done_ = true;
    Notify(kDirtyMessages);

    if (!a.text.empty()) {
        const UiMessage& u = messages_[messages_.size() - 2];
        turns_.push_back({u.id, u.sent.empty() ? u.text : u.sent, a.id, a.text, p_.system.UnixSeconds()});
        SaveChat();
        if (policy_.follow_ups) FetchFollowUps();
    }
    fsm_.Handle(ConvEvent::StreamDone);
    MaybeSpeechDone();
}

void AppController::AbortTurn() {
    bool native_running = native_turn_ && !messages_.empty() && messages_.back().streaming;
    StopNative(native_running);
    if (chat_req_) { p_.http.Cancel(chat_req_); chat_req_ = 0; }
    for (auto& t : tts_)
        if (t.req && !t.done) p_.http.Cancel(t.req);
    tts_.clear();
    next_play_ = 0;
    read_aloud_ = false;
    p_.audio_out.Stop();
    sse_.Reset();
    splitter_.Reset();
    stream_done_ = true;
    if (!messages_.empty() && messages_.back().streaming) {
        UiMessage& a = messages_.back();
        a.streaming = false;
        a.interrupted = true;
        if (native_running) {
            if (!a.text.empty()) native_parent_ = a.id;  // OpenWebUI speichert den Teil beim Abbruch
            else messages_.pop_back();
        } else if (a.text.empty()) {
            messages_.pop_back();  // leere Antwort nicht anzeigen
        } else {
            const UiMessage& u = messages_[messages_.size() - 2];
            turns_.push_back({u.id, u.sent.empty() ? u.text : u.sent, a.id, a.text, p_.system.UnixSeconds()});
            SaveChat();
        }
        Notify(kDirtyMessages);
    }
}

void AppController::Cancel() {
    if (fsm_.state() == ConvState::Listening) p_.audio_in.StopAndTakeWav();
    if (stt_req_) { p_.http.Cancel(stt_req_); stt_req_ = 0; }
    AbortTurn();
    fsm_.Handle(ConvEvent::Cancel);
}

void AppController::SetDefaultModel(const std::string& id) {
    if (id.empty()) return;
    p_.storage.Set("model", id);
    if (id == cfg_.model) { pending_model_.clear(); return; }
    bool idle = fsm_.state() == ConvState::Idle || fsm_.state() == ConvState::Error;
    if (messages_.empty() && idle) {
        cfg_.model = id;
        Notify(kDirtyModels);
    } else {
        pending_model_ = id;  // laufendes Gespräch nicht umwerfen
    }
}

void AppController::NewChat() {
    if (!pending_model_.empty()) {
        cfg_.model = std::move(pending_model_);
        pending_model_.clear();
        Notify(kDirtyModels);
    }
    Cancel();
    messages_.clear();
    DropPinnedImages();
    follow_ups_.clear();
    turns_.clear();
    chat_id_.clear();
    base_parent_.clear();
    native_parent_.clear();
    remote_running_ = false;
    branch_chosen_.clear();
    if (!queue_.empty() || !restore_chat_.empty()) {
        queue_.clear();
        restore_chat_.clear();
        SaveQueue();
    }
    chat_offline_ = 0;
    if (refresh_req_) { p_.http.Cancel(refresh_req_); refresh_req_ = 0; }
    StopNative(false);
    save_pending_ = false;
    ++chat_gen_;
    error_.reset();
    Notify(kDirtyMessages | kDirtyFollowUps | kDirtyError);
}

// ---------------------------------------------------------------- Sprachausgabe

void AppController::ReadAloud(std::string_view text) {
    if (fsm_.state() != ConvState::Idle && fsm_.state() != ConvState::Error) Cancel();
    AbortTurn();
    error_.reset();
    turn_start_ = p_.system.NowMs();
    speech_this_turn_ = true;
    read_aloud_ = true;
    splitter_.Reset();
    splitter_.Feed(text);
    splitter_.Flush();
    Notify(kDirtyState);
}

bool AppController::reading_aloud() const {
    return read_aloud_ && speech_this_turn_ && (next_play_ < tts_.size() || p_.audio_out.Busy());
}

void AppController::QueueSentence(const std::string& s) {
    if (!speech_this_turn_) return;
    TtsItem item;
    item.text = s;
    item.block = tag_block_;
    tts_.push_back(std::move(item));
    PumpTts();
}

void AppController::PumpTts() {
    size_t in_flight = 0;
    for (const auto& t : tts_) in_flight += t.requested && !t.done;
    std::string voice = cfg_.voice;
    if (voice.empty())
        if (const ModelInfo* m = current_model()) voice = m->voice;
    for (size_t i = next_play_; i < tts_.size() && in_flight < kMaxTtsInFlight; ++i) {
        TtsItem& t = tts_[i];
        if (t.requested) continue;
        t.requested = true;
        ++in_flight;
        size_t idx = i;
        // Der Index bleibt gültig: tts_ wird nur am Ende ergänzt und nur in AbortTurn geleert
        // (dort werden alle offenen Anfragen abgebrochen).
        t.req = Send(MakeRequest("POST", "/api/v1/audio/speech", BuildSpeechRequest(t.text, voice)),
            {[this, idx](const HttpHead& h) { tts_[idx].status = h.status; },
             [this, idx](std::string_view d) { tts_[idx].audio.append(d); },
             [this, idx](HttpError e) {
                 TtsItem& item = tts_[idx];
                 item.done = true;
                 if (e != HttpError::None || item.status != 200 || item.audio.empty()) {
                     item.failed = true;
                     if (item.status == 404 || item.status >= 500 || item.status == 401 || item.status == 403) {
                         // Sprachausgabe fehlt auf der Instanz: Text läuft weiter, nur ein Hinweis
                         speech_this_turn_ = false;
                         SetError(StrId::TtsMissing, {}, false);
                     }
                 }
                 PumpPlayback();
                 PumpTts();
                 MaybeSpeechDone();
             }});
    }
}

void AppController::PumpPlayback() {
    while (next_play_ < tts_.size() && tts_[next_play_].done) {
        TtsItem& t = tts_[next_play_++];
        if (t.failed) continue;
        if (latency_.first_audio < 0) latency_.first_audio = p_.system.NowMs() - turn_start_;
        if (book_.active) book_played_.push_back(t.block);
        p_.audio_out.Enqueue(std::move(t.audio));
        t.audio.clear();
        t.audio.shrink_to_fit();
    }
}

void AppController::MaybeSpeechDone() {
    if (fsm_.state() != ConvState::Answering || !stream_done_) return;
    bool tts_left = next_play_ < tts_.size() && speech_this_turn_;
    if (tts_left || p_.audio_out.Busy()) return;
    fsm_.Handle(ConvEvent::SpeechDone);
}

// ---------------------------------------------------------------- Spracheingabe

void AppController::PttDown(bool dictate) {
    if (fsm_.state() == ConvState::Listening) return;
    dictate_ = dictate;
    if (stt_tail_due_ >= 0) {  // im Nachlauf erneut gedrückt: Aufnahme läuft einfach weiter
        stt_tail_due_ = -1;
        fsm_.Handle(ConvEvent::PttDown);
        return;
    }
    if (stt_req_) { p_.http.Cancel(stt_req_); stt_req_ = 0; }
    AbortTurn();  // Barge-in
    error_.reset();
    p_.system.Haptic(20);
    p_.audio_in.Start();
    WarmUp();  // Verbindungen aufbauen, während noch gesprochen wird
    turn_start_ = p_.system.NowMs();
    latency_ = {};
    fsm_.Handle(ConvEvent::PttDown);
}

void AppController::WarmUp() {
    if (link_ == NetLink::None || cfg_.url_primary.empty()) return;
    p_.http.Warm(urls_.Current(link_) + "/health");
    if (has_hub() && cfg_.hub_relay && cfg_.native) {
        std::string base = cfg_.hub_url;
        while (!base.empty() && base.back() == '/') base.pop_back();
        p_.http.Warm(base + "/health");
    }
}

void AppController::HandsFree() {
    if (fsm_.state() == ConvState::Listening) return;
    hf_active_ = true;  // vor PttDown: die Oberfläche zeigt beim Zustandswechsel schon den Freihand-Hinweis
    hf_start_ = p_.system.NowMs();
    hf_voice_ = -1;
    PttDown();
    if (fsm_.state() != ConvState::Listening) hf_active_ = false;
}

void AppController::TickHandsFree() {
    if (fsm_.state() != ConvState::Listening || stt_tail_due_ >= 0) { hf_active_ = false; return; }
    int64_t now = p_.system.NowMs();
    float lv = p_.audio_in.Level();
    if (lv >= kHandsFreeSpeech) hf_voice_ = now;
    if (lv < 0 && now - hf_start_ >= kHandsFreeBlindMs) {  // ohne Pegel: feste Länge
        hf_active_ = false;
        PttUp();
    } else if (hf_voice_ >= 0 && now - hf_voice_ >= kHandsFreePauseMs) {
        hf_active_ = false;  // Sprechpause: Frage ist zu Ende
        PttUp();
    } else if (hf_voice_ < 0 && now - hf_start_ >= kHandsFreeNoSpeechMs) {
        hf_active_ = false;  // niemand spricht: leise abbrechen
        Cancel();
    } else if (now - hf_start_ >= kHandsFreeMaxMs) {
        hf_active_ = false;
        PttUp();
    }
}

void AppController::PttUp() {
    hf_active_ = false;
    if (fsm_.state() != ConvState::Listening) return;
    p_.system.Haptic(10);
    turn_start_ = p_.system.NowMs();  // Budget zählt ab Loslassen
    fsm_.Handle(ConvEvent::PttUp);   // Anzeige wechselt sofort, die Aufnahme läuft kurz nach
    if (cfg_.stt_tail_ms > 0) {
        stt_tail_due_ = p_.system.NowMs() + cfg_.stt_tail_ms;
        return;
    }
    FinishRecording();
}

void AppController::FinishRecording() {
    stt_tail_due_ = -1;
    std::string wav = p_.audio_in.StopAndTakeWav();
    if (fsm_.state() != ConvState::Transcribing) return;  // inzwischen abgebrochen
    if (wav.size() < kMinWavBytes) {
        fsm_.Handle(ConvEvent::TranscriptEmpty);
        return;
    }
    if (!CheckNetwork()) {
        fsm_.Handle(ConvEvent::Failure);
        return;
    }
    Transcribe(std::move(wav));
}

void AppController::Transcribe(std::string wav) {
    // OpenWebUI 0.14 verlangt einen audio/*-Typ und die Endung .wav/.ogg (siehe docs/api-compat.md)
    char boundary[40];
    std::snprintf(boundary, sizeof boundary, "owuiink%08x%08x", unsigned(p_.system.Random()),
                  unsigned(p_.system.Random()));
    std::string body = BuildMultipartFile(boundary, "file", "speech.wav", "audio/wav", wav, SttLanguage());
    wav.clear();
    auto req = MakeRequest("POST", "/api/v1/audio/transcriptions", std::move(body),
                           ("multipart/form-data; boundary=" + std::string(boundary)).c_str());
    auto head = std::make_shared<HttpHead>();
    auto resp = std::make_shared<std::string>();
    stt_req_ = Send(std::move(req),
        {[head](const HttpHead& h) { *head = h; },
         [resp](std::string_view d) { if (resp->size() < kMaxErrorBody * 4) resp->append(d); },
         [this, head, resp](HttpError e) {
             stt_req_ = 0;
             bool dictate = dictate_;
             if (e != HttpError::None || head->status != 200) {
                 HandleHttpFailure(head->status, e, *resp, StrId::SttMissing);
                 dictate_ = false;
                 fsm_.Handle(ConvEvent::Failure);
                 return;
             }
             auto text = ParseTranscription(*resp);
             std::string t = text ? *text : "";
             while (!t.empty() && (t.back() == ' ' || t.back() == '\n')) t.pop_back();
             while (!t.empty() && t.front() == ' ') t.erase(0, 1);
             latency_.transcript = p_.system.NowMs() - turn_start_;
             if (t.empty()) {
                 dictate_ = false;
                 fsm_.Handle(ConvEvent::TranscriptEmpty);
                 SetError(StrId::NothingUnderstood, {}, false);
                 return;
             }
             if (dictate) {  // Diktat: nichts senden, Text geht ins Textfeld der Tastatur
                 dictate_ = false;
                 fsm_.Handle(ConvEvent::TranscriptEmpty);  // zurück nach Bereit
                 dictation_ = std::move(t);
                 Notify(kDirtyDictation);
                 return;
             }
             if (std::string rest; IsNotePrefix(t, &rest)) {  // „Notiz: …“ → speichern statt fragen
                 fsm_.Handle(ConvEvent::TranscriptEmpty);
                 SaveNote({}, {}, std::move(rest));
                 return;
             }
             fsm_.Handle(ConvEvent::TranscriptReady);
             StartTurn(std::move(t));
         }});
}

// ---------------------------------------------------------------- Verlauf & Vorschläge

void AppController::SaveChat() {
    if (turns_.empty()) return;
    if (save_req_) {  // eine Speicherung läuft: danach den neuesten Stand nachschieben
        save_pending_ = true;
        return;
    }
    save_pending_ = false;
    std::string title = Truncate(turns_.front().user_content, kTitleChars);
    std::string path = chat_id_.empty() ? "/api/v1/chats/new" : "/api/v1/chats/" + chat_id_;
    auto head = std::make_shared<HttpHead>();
    auto resp = std::make_shared<std::string>();
    bool is_new = chat_id_.empty();
    // Geladener Chat: nur neue Nachrichten anhängen, Titel und Zweige aus der Weboberfläche bleiben
    std::string body = base_parent_.empty() ? BuildChatSave(title, cfg_.model, turns_)
                                            : BuildChatExtend(base_parent_, cfg_.model, turns_);
    save_req_ = Send(MakeRequest("POST", path, std::move(body)),
        {[head](const HttpHead& h) { *head = h; },
         [resp](std::string_view d) { if (resp->size() < (1u << 20)) resp->append(d); },
         [this, head, resp, is_new, gen = chat_gen_](HttpError e) {
             save_req_ = 0;
             if (gen != chat_gen_) {  // inzwischen neuer Chat: dessen Stand speichern, alte ID verwerfen
                 if (save_pending_) SaveChat();
                 return;
             }
             if (e == HttpError::None && head->status == 200 && is_new)
                 if (auto id = ParseChatId(*resp)) chat_id_ = *id;
             if (e == HttpError::None && head->status == 200) MarkChatSeen();
             // Fehler beim Speichern stören das Gespräch nicht; nächster Durchlauf speichert erneut.
             if (save_pending_) SaveChat();
         }});
}

// ---------------------------------------------------------------- nativer Ablauf

void AppController::Tick(int64_t now_ms) {
    now_ = now_ms;
    if (words_.dirty()) SaveWords(false);
    if (has_hub() && !photo_ && p_.system.NowMs() >= photo_due_) CheckPhoto();
    if (stt_tail_due_ >= 0 && p_.system.NowMs() >= stt_tail_due_) FinishRecording();
    if (hf_active_) TickHandsFree();
    TickWorkshop(now_ms);
    if (book_.active) TickBook();
    // Warteschlange: nächste Frage, sobald die vorige beantwortet ist (nicht während Vorlesen oder Aufnahme)
    if (!queue_.empty() && link_ != NetLink::None && fsm_.state() == ConvState::Idle && !p_.audio_out.Busy())
        SendQueuedQuestion();
    TickInbox(now_ms);
    TickReminders(now_ms);
    if (audio_test_.recording || audio_test_.playing) TickAudioTest();
    PumpDownloads();
    if (meeting_.active && !meeting_.paused) {
        int64_t t = p_.system.NowMs();
        if (t - meeting_chunk_start_ >= kMeetingSegmentMs) MeetingCut(false);
        else if ((meeting_.elapsed_ms + t - meeting_tick_) / 1000 != meeting_.elapsed_ms / 1000) {
            meeting_.elapsed_ms += t - meeting_tick_;
            meeting_tick_ = t;
            Notify(kDirtyMeeting);  // Uhr weiterzählen
        }
    }
    if (meeting_.any() && meeting_.waiting() > 0 && !meeting_req_) MeetingPump();
    if (native_turn_ && !poll_req_ && poll_due_ >= 0 && now_ms >= poll_due_ && !chat_id_.empty()) PollLive();
}

void AppController::StopNative(bool cancel_on_server) {
    if (poll_req_) { p_.http.Cancel(poll_req_); poll_req_ = 0; }
    if (relay_req_) { p_.http.Cancel(relay_req_); relay_req_ = 0; }
    if (cancel_on_server && !chat_id_.empty()) {
        // Lauf in OpenWebUI beenden (speichert den bisherigen Text)
        Send(MakeRequest("POST", "/api/v1/chats/" + chat_id_ + "/runs/cancel", "{}"), {[](const HttpHead&) {}, nullptr, nullptr});
    }
    bool had_tool = !native_tool_.empty();
    native_turn_ = false;
    native_tool_.clear();
    poll_due_ = -1;
    followups_until_ = 0;
    if (had_tool) Notify(kDirtyState);
}

void AppController::PollLive() {
    if (poll_req_ || chat_id_.empty()) return;
    poll_due_ = -1;
    uint32_t gen = chat_gen_;
    std::string mid = live_msg_id_;
    auto head = std::make_shared<HttpHead>();
    auto resp = std::make_shared<std::string>();
    poll_req_ = Send(MakeRequest("GET", "/api/v1/chats/" + chat_id_),
        {[head](const HttpHead& h) { *head = h; },
         [resp](std::string_view d) { if (resp->size() < (16u << 20)) resp->append(d); },  // Galerien als data:-Bilder sind groß
         [this, head, resp, gen, mid](HttpError e) {
             poll_req_ = 0;
             if (gen != chat_gen_ || mid != live_msg_id_ || !native_turn_) return;  // veraltet
             if (e != HttpError::None || head->status != 200 || !IsJsonContentType(head->content_type)) {
                 // kurze Aussetzer (z. B. WLAN → 4G) abwarten, dann Fehler zeigen
                 if (++poll_failures_ > 8) {
                     std::string body = *resp;
                     int status = head->status;
                     AbortTurn();
                     HandleHttpFailure(status, e, body, StrId::RequestFailed);
                     fsm_.Handle(ConvEvent::Failure);
                     return;
                 }
                 poll_due_ = now_ + 1000;
                 return;
             }
             poll_failures_ = 0;
             OnLive(ParseLiveMessage(*resp, mid));
         }});
}

void AppController::OnLive(const LiveMessage& lm) {
    int interval = policy_.follow_ups ? 400 : 1000;  // Datensparmodus: seltener nachsehen
    bool streaming = !messages_.empty() && messages_.back().id == live_msg_id_ && messages_.back().streaming;
    if (streaming && lm.found) {
        UiMessage& a = messages_.back();
        if (lm.tool_running != native_tool_) {
            native_tool_ = lm.tool_running;
            Notify(kDirtyState);
        }
        std::string st = LocalizeStatus(lm.status, cfg_.lang == UiLang::De);
        if (st != live_status_ || lm.status_done != live_status_done_) {
            live_status_ = std::move(st);
            live_status_done_ = lm.status_done;
            Notify(kDirtyState);
        }
        std::string vis = lm.done ? StripHiddenBlocks(lm.content) : VisiblePrefix(lm.content);
        if (vis.size() > a.text.size() && vis.compare(0, a.text.size(), a.text) == 0) {
            std::string delta = vis.substr(a.text.size());
            if (a.text.empty() && latency_.first_token < 0) {
                latency_.first_token = p_.system.NowMs() - turn_start_;
                fsm_.Handle(ConvEvent::FirstToken);
            }
            a.text = std::move(vis);
            if (speech_this_turn_) splitter_.Feed(delta);
            Notify(kDirtyMessages);
        } else if (vis != a.text) {
            a.text = std::move(vis);  // Text wurde umgeschrieben (selten): nur anzeigen
            Notify(kDirtyMessages);
        }
        if (lm.embed_images.size() != a.images.size()) {
            a.images = TakeEmbedImages(a.id, lm.embed_images);
            Notify(kDirtyMessages);
        }
        if (lm.sources.size() != a.sources.size()) {
            a.sources = lm.sources;
            Notify(kDirtyMessages);
        }
        if (lm.done) {
            if (!lm.error.empty() && a.text.empty()) {
                std::string err = lm.error;
                AbortTurn();
                SetError(StrId::RequestFailed, err);
                fsm_.Handle(ConvEvent::Failure);
                return;
            }
            FinishNativeTurn();
            followups_until_ = now_ + 15000;  // Vorschläge erzeugt OpenWebUI kurz danach
        }
    }
    if (!lm.follow_ups.empty() && lm.follow_ups != follow_ups_ && policy_.follow_ups) {
        follow_ups_ = lm.follow_ups;
        followups_until_ = 0;
        Notify(kDirtyFollowUps);
    }
    bool still_streaming = !messages_.empty() && messages_.back().id == live_msg_id_ && messages_.back().streaming;
    if (relay_req_ && (still_streaming || (followups_until_ > now_ && policy_.follow_ups))) poll_due_ = -1;  // Hub liefert
    else if (still_streaming) poll_due_ = now_ + interval;
    else if (followups_until_ > now_ && policy_.follow_ups) poll_due_ = now_ + 1000;
    else StopNative(false);
}

void AppController::StartRelay() {
    if (relay_req_) { p_.http.Cancel(relay_req_); relay_req_ = 0; }
    HttpRequest req = HubRequest("GET", "/api/device/live?chat=" + chat_id_ + "&msg=" + live_msg_id_);
    req.headers.emplace_back("Accept", "text/event-stream");
    if (!cfg_.api_key.empty()) req.headers.emplace_back("X-OWUI-Key", cfg_.api_key);  // Chat gehört diesem Konto
    poll_due_ = -1;
    relay_sse_.Reset();
    relay_head_ = {};
    uint32_t gen = chat_gen_;
    std::string mid = live_msg_id_;
    auto finished = std::make_shared<bool>(false);
    uint32_t id = Send(std::move(req),
        {[this](const HttpHead& h) { relay_head_ = h; },
         [this, gen, mid](std::string_view d) {
             if (gen != chat_gen_ || mid != live_msg_id_) return;
             if (relay_head_.status == 200 && StartsWith(relay_head_.content_type, "text/event-stream")) relay_sse_.Feed(d);
         },
         [this, gen, mid, finished](HttpError e) {
             *finished = true;
             relay_req_ = 0;
             if (gen != chat_gen_ || mid != live_msg_id_ || !native_turn_) return;
             if (relay_head_.status == 404 || relay_head_.status == 405)
                 relay_off_until_ = now_ + 10 * 60 * 1000;  // Hub kennt das Relay nicht
             // Relay zu Ende oder abgebrochen: selbst weiter abfragen, solange noch etwas fehlt
             bool streaming = !messages_.empty() && messages_.back().id == live_msg_id_ && messages_.back().streaming;
             if (streaming || (followups_until_ > now_ && follow_ups_.empty() && policy_.follow_ups)) {
                 if (!poll_req_) poll_due_ = now_ + (e == HttpError::None && relay_head_.status == 200 ? 0 : 200);
             } else {
                 StopNative(false);
             }
         }});
    if (!*finished) relay_req_ = id;
}

void AppController::OnRelayEvent(const SseEvent& e) {
    if (!native_turn_) return;
    if (e.event == "poll") { PollLive(); return; }  // Nachricht zu groß fürs Relay (Bilder): einmal selbst holen
    if (e.event == "end" || e.data.empty()) return;
    OnLive(ParseLiveMessage(e.data, live_msg_id_));
}

void AppController::FinishNativeTurn() {
    UiMessage& a = messages_.back();
    a.streaming = false;
    if (!native_tool_.empty()) native_tool_.clear();
    if (speech_this_turn_) splitter_.Flush();
    stream_done_ = true;
    native_parent_ = a.id;
    MarkChatSeen();
    Notify(kDirtyMessages | kDirtyState);
    fsm_.Handle(ConvEvent::StreamDone);
    MaybeSpeechDone();
}


// ---------------------------------------------------------------- HTTP-Hilfen (OpenWebUI, Hub)

void AppController::Fetch(const char* method, const std::string& path, std::string body, size_t max,
                          std::function<void(const HttpHead&, HttpError, std::string&)> done, uint32_t* slot) {
    FetchReq(MakeRequest(method, path, std::move(body)), max, std::move(done), slot);
}

HttpRequest AppController::HubRequest(const char* method, const std::string& path) {
    HttpRequest r;
    r.method = method;
    std::string base = cfg_.hub_url;
    while (!base.empty() && base.back() == '/') base.pop_back();
    r.url = base + path;
    r.headers.emplace_back("X-OWUI-Ink", "1");  // der Hub verlangt ihn bei Änderungen (Schutz gegen Cross-Site)
    if (!cfg_.hub_auth.empty()) r.headers.emplace_back("Authorization", cfg_.hub_auth);
    return r;
}

void AppController::HubCall(const char* method, const std::string& path, std::string body,
                            std::function<void(int, std::string&)> done,
                            std::vector<std::pair<std::string, std::string>> headers) {
    HttpRequest r = HubRequest(method, path);
    if (!body.empty()) {
        if (headers.empty()) r.headers.emplace_back("Content-Type", "application/json");
        r.body = std::move(body);
    }
    for (auto& h : headers) r.headers.push_back(std::move(h));
    FetchReq(std::move(r), 256 * 1024, [done](const HttpHead& h, HttpError e, std::string& resp) {
        if (done) done(e == HttpError::None ? h.status : 0, resp);
    });
}

void AppController::FetchReq(HttpRequest req, size_t max,
                             std::function<void(const HttpHead&, HttpError, std::string&)> done, uint32_t* slot) {
    auto head = std::make_shared<HttpHead>();
    auto resp = std::make_shared<std::string>();
    auto finished = std::make_shared<bool>(false);  // Send kann sofort scheitern: dann keine Kennung merken
    uint32_t id = Send(std::move(req),
        {[head](const HttpHead& h) { *head = h; },
         [resp, max](std::string_view d) { if (resp->size() < max) resp->append(d); },
         [head, resp, done, slot, finished](HttpError e) {
             *finished = true;
             if (slot) *slot = 0;
             done(*head, e, *resp);
         }});
    if (slot && !*finished) *slot = id;
}

// ---------------------------------------------------------------- Chats öffnen

void AppController::DiscussNote(const std::string& md) {
    NewChat();
    SubmitText(md);
}

void AppController::OpenChat(const std::string& id) {
    if (open_req_) p_.http.Cancel(open_req_);
    auto head = std::make_shared<HttpHead>();
    auto resp = std::make_shared<std::string>();
    if (id != restore_chat_) {  // anderer Chat gewählt: die Warteschlange geht in diesen
        restore_chat_.clear();
        if (!queue_.empty()) SaveQueue();
    }
    open_req_ = Send(MakeRequest("GET", "/api/v1/chats/" + id),
        {[head](const HttpHead& h) { *head = h; },
         [resp](std::string_view d) { if (resp->size() < (16u << 20)) resp->append(d); },
         [this, head, resp, id](HttpError e) {
             open_req_ = 0;
             bool ok = e == HttpError::None && head->status == 200 && IsJsonContentType(head->content_type);
             if (ok && ApplyOpenedChat(*resp, 0)) {
                 if (resp->size() <= cache_->MaxEntry(CacheKind::Chat))
                     cache_->Put(CacheKind::Chat, id, *resp, p_.system.UnixSeconds());
                 return;
             }
             std::string raw;
             int64_t saved = 0;
             if (IsOfflineError(head->status, e) && cache_->Get(CacheKind::Chat, id, raw, &saved) &&
                 ApplyOpenedChat(raw, saved)) {
                 NoticeOffline(saved);
                 return;
             }
             if (id == restore_chat_) {
                 if (!IsOfflineError(head->status, e)) {
                     // Chat gibt es nicht mehr: die Warteschlange geht in einen neuen Chat
                     restore_chat_.clear();
                     SaveQueue();
                     ShowQueuedPlaceholders();
                     Notify(kDirtyState);
                 }
                 return;  // ohne Netz: still später erneut (SendQueuedQuestion)
             }
             HandleHttpFailure(head->status, e, *resp, StrId::RequestFailed);
         }});
}

bool AppController::ApplyOpenedChat(const std::string& raw, int64_t offline_saved) {
    std::optional<LoadedChat> chat = ParseChat(raw);
    if (!chat) return false;
    // Nach einem Neustart: die gemerkte Warteschlange gehört zu diesem Chat und bleibt erhalten
    std::vector<QueuedQuestion> keep;
    if (!restore_chat_.empty() && chat->id == restore_chat_) keep = queue_;
    NewChat();  // laufendes Gespräch beenden, Zustand leeren
    chat_id_ = chat->id;
    chat_offline_ = offline_saved;
    MergeLoaded(*chat);
    if (!offline_saved) MarkChatSeen();
    if (!keep.empty()) {
        queue_ = std::move(keep);
        SaveQueue();
        ShowQueuedPlaceholders();
        Notify(kDirtyState);
    }
    // Assistent des Chats übernehmen, wenn es ihn auf der Instanz (noch) gibt
    for (const auto& mi : models_)
        if (mi.id == chat->model && cfg_.model != mi.id) {
            cfg_.model = mi.id;
            p_.storage.Set("model", mi.id);
            Notify(kDirtyModels);
        }
    Notify(kDirtyMessages | kDirtyFollowUps);
    return true;
}

UiMessage AppController::FromLoaded(const LoadedMessage& m) {
    std::string text = m.role == "assistant" ? StripHiddenBlocks(m.content) : m.content;
    UiMessage u{m.id, m.role, std::move(text), {}, false, false, {}, TakeEmbedImages(m.id, m.embed_images), {}, 0};
    u.siblings = m.siblings;
    u.branch = m.branch;
    return u;
}

bool AppController::MergeLoaded(const LoadedChat& chat) {
    // Ab der ersten abweichenden Nachricht ersetzen; was gleich ist, bleibt (Bilder, Quellen, Ansicht)
    size_t i = 0;
    for (; i < chat.path.size() && i < messages_.size(); ++i) {
        const LoadedMessage& l = chat.path[i];
        const UiMessage& u = messages_[i];
        if (l.id != u.id) break;
        if (l.role == "assistant" && StripHiddenBlocks(l.content) != u.text) break;
        if (l.embed_images.size() != u.images.size()) break;
        if (l.siblings != u.siblings) break;
    }
    bool running = !chat.path.empty() && chat.path.back().role == "assistant" && !chat.path.back().done;
    bool changed = i < chat.path.size() || i < messages_.size();
    if (changed) {
        std::vector<UiMessage> old(std::make_move_iterator(messages_.begin() + static_cast<std::ptrdiff_t>(i)),
                                   std::make_move_iterator(messages_.end()));
        messages_.erase(messages_.begin() + static_cast<std::ptrdiff_t>(i), messages_.end());
        for (size_t k = 0; i < chat.path.size(); ++i, ++k) {
            UiMessage m = FromLoaded(chat.path[i]);
            // Quellen liefert der gespeicherte Chat nicht mit: vom Gerät bekannte behalten
            if (k < old.size() && old[k].id == m.id) m.sources = std::move(old[k].sources);
            messages_.push_back(std::move(m));
        }
        // Alles steht jetzt in OpenWebUI: neue Fragen hängen an die letzte Nachricht des Zweigs
        base_parent_ = chat.path.empty() ? std::string() : chat.path.back().id;
        native_parent_ = base_parent_;
        turns_.clear();
        follow_ups_.clear();
    }
    if (running != remote_running_) {
        remote_running_ = running;
        changed = true;
    }
    return changed;
}

void AppController::MarkChatSeen() {
    if (chat_id_.empty()) return;
    p_.storage.Set("chat_seen", chat_id_ + "\n" + std::to_string(p_.system.UnixSeconds()));
}

bool AppController::can_refresh() const {
    return !chat_id_.empty() && fsm_.state() == ConvState::Idle && !native_turn_ && !save_req_ && !save_pending_ &&
           !open_req_ && !refresh_req_;
}

void AppController::RefreshChat() {
    if (can_refresh()) ReloadChat({});
}

void AppController::SwitchBranch(const std::string& msg_id, int dir) {
    if (!can_refresh()) return;
    for (const auto& m : messages_) {
        if (m.id != msg_id) continue;
        int n = static_cast<int>(m.siblings.size());
        int to = m.branch + dir;
        if (n < 2 || to < 0 || to >= n) return;
        ReloadChat(m.siblings[static_cast<size_t>(to)]);
        return;
    }
}

void AppController::ReloadChat(const std::string& via) {
    auto head = std::make_shared<HttpHead>();
    auto resp = std::make_shared<std::string>();
    refresh_req_ = Send(MakeRequest("GET", "/api/v1/chats/" + chat_id_),
        {[head](const HttpHead& h) { *head = h; },
         [resp](std::string_view d) { if (resp->size() < (16u << 20)) resp->append(d); },
         [this, head, resp, via, gen = chat_gen_, id = chat_id_](HttpError e) {
             refresh_req_ = 0;
             Notify(kDirtyState);
             // Inzwischen anderer Chat, eigene Frage oder Speichern: Ergebnis verwerfen
             if (gen != chat_gen_ || id != chat_id_ || fsm_.state() != ConvState::Idle || native_turn_ ||
                 save_req_ || save_pending_)
                 return;
             if (e != HttpError::None || head->status != 200 || !IsJsonContentType(head->content_type)) return;
             // Zweig gewählt: diesem folgen; sonst den bisher gezeigten Zweig halten, falls er noch existiert
             std::string path_via = via;
             if (path_via.empty() && !messages_.empty() && !branch_chosen_.empty()) path_via = branch_chosen_;
             auto chat = ParseChat(*resp, path_via);  // Nachladen ist still: Fehler stören das Gespräch nicht
             if (!chat || chat->id != chat_id_) return;
             if (resp->size() <= cache_->MaxEntry(CacheKind::Chat))
                 cache_->Put(CacheKind::Chat, id, *resp, p_.system.UnixSeconds());
             chat_offline_ = 0;
             if (!via.empty()) branch_chosen_ = via;
             if (MergeLoaded(*chat)) Notify(kDirtyMessages | kDirtyFollowUps);
             MarkChatSeen();
         }});
    Notify(kDirtyState);
}

void AppController::FetchFollowUps() {
    std::vector<ChatMessage> msgs;
    for (const auto& m : messages_)
        if (!m.text.empty()) msgs.push_back({m.role, m.text});
    auto head = std::make_shared<HttpHead>();
    auto resp = std::make_shared<std::string>();
    followup_req_ = Send(MakeRequest("POST", "/api/v1/system_model/follow_up/completions",
                                     BuildFollowUpRequest(cfg_.model, msgs)),
        {[head](const HttpHead& h) { *head = h; },
         [resp](std::string_view d) { if (resp->size() < kMaxErrorBody * 4) resp->append(d); },
         [this, head, resp](HttpError e) {
             followup_req_ = 0;
             if (e != HttpError::None || head->status != 200) return;  // Vorschläge sind optional
             follow_ups_ = ParseFollowUps(*resp);
             Notify(kDirtyFollowUps);
         }});
}

// ---------------------------------------------------------------- Netz

void AppController::SetLinkState(const LinkState& s) {
    link_state_ = s;
    NetLink before = link_;
    link_ = SelectLink(cfg_.net_mode, s);
    if (link_ != before) urls_.OnLinkChanged();
    policy_ = MakeTransferPolicy(link_, cfg_.data_saver);
    Notify(kDirtyNet);
    if (before == NetLink::None && link_ != NetLink::None) {
        FlushNotes();          // offline gemerkte Notizen nachreichen
        FlushInboxOps();       // Gelesen-Markierungen und Antworten aus dem Offline-Betrieb
        SendQueuedQuestion();  // und die offline gestellte Frage
    }
}

void AppController::SetNetMode(NetMode m) {
    cfg_.net_mode = m;
    p_.storage.Set("net_mode", std::to_string(static_cast<int>(m)));
    SetLinkState(link_state_);
}

void AppController::SetDataSaver(DataSaver d) {
    cfg_.data_saver = d;
    p_.storage.Set("data_saver", std::to_string(static_cast<int>(d)));
    SetLinkState(link_state_);
}

void AppController::SetSpeech(bool on) {
    cfg_.speech = on;
    p_.storage.Set("speech", on ? "1" : "0");
    if (!on && speech_this_turn_) {  // laufende Sprachausgabe sofort beenden, Text läuft weiter
        for (auto& t : tts_)
            if (t.req && !t.done) p_.http.Cancel(t.req);
        tts_.clear();
        next_play_ = 0;
        speech_this_turn_ = false;
        splitter_.Reset();
        fsm_.set_speech_enabled(false);
        p_.audio_out.Stop();
        MaybeSpeechDone();
    }
    Notify(kDirtyState);
}

void AppController::SetLanguage(UiLang lang) {
    cfg_.lang = lang;
    SetUiLang(lang);
    words_.SetLang(lang);
    p_.storage.Set("lang", lang == UiLang::De ? "de" : "en");
    Notify(kDirtyState);
}

void AppController::SetWebSearch(bool on) {
    cfg_.web_search = on;
    p_.storage.Set("web_search", on ? "1" : "0");
}

}  // namespace owui

namespace owui {

// ---------------------------------------------------------------- Offline

std::string AppController::AccountKey() const {
    uint64_t h = 1469598103934665603ull;  // FNV-1a: Listen getrennt je Konto, ohne den Schlüssel selbst zu speichern
    for (char c : cfg_.api_key) {
        h ^= static_cast<unsigned char>(c);
        h *= 1099511628211ull;
    }
    char buf[9];
    std::snprintf(buf, sizeof buf, "%08x", static_cast<unsigned>(h >> 32));
    return buf;
}

std::string AppController::OfflineLabel(int64_t saved) const {
    char when[32] = "?";
    if (saved > 0) {
        std::time_t t = static_cast<std::time_t>(saved);
        std::time_t now = static_cast<std::time_t>(p_.system.UnixSeconds());
        std::tm a{}, b{};
        localtime_r(&t, &a);
        localtime_r(&now, &b);
        bool today = a.tm_year == b.tm_year && a.tm_yday == b.tm_yday;
        std::strftime(when, sizeof when, today ? "%H:%M" : "%d.%m. %H:%M", &a);
    }
    char buf[96];
    std::snprintf(buf, sizeof buf, Tr(StrId::OfflineState), when);
    return buf;
}

void AppController::NoticeOffline(int64_t saved) { SetNotice(OfflineLabel(saved)); }

int AppController::offline_chapters(const BookInfo& b) const {
    int n = 0;
    for (size_t i = 0; i < b.chapters.size(); ++i)
        if (cache_->Has(CacheKind::Chapter, ChapterKey(b.id, static_cast<int>(i)))) ++n;
    return n;
}

void AppController::QueueChapters(const std::string& book_id, int from, int count) {
    const BookInfo* book = nullptr;
    for (const BookInfo& b : books_)
        if (b.id == book_id) book = &b;
    if (!book) return;
    for (int c = from; c < from + count && c < static_cast<int>(book->chapters.size()); ++c) {
        if (c < 0 || cache_->Has(CacheKind::Chapter, ChapterKey(book_id, c))) continue;
        bool queued = false;
        for (const auto& q : dl_queue_) queued = queued || (q.first == book_id && q.second == c);
        if (!queued) dl_queue_.emplace_back(book_id, c);
    }
}

void AppController::DownloadBook(const std::string& book_id) {
    const BookInfo* book = nullptr;
    for (const BookInfo& b : books_)
        if (b.id == book_id) book = &b;
    if (!book || !has_hub()) return;
    if (!CheckNetwork()) return;
    // anderes Buch lief noch: dessen Rest verwerfen, das Vorladen bleibt
    if (book_dl_.active && book_dl_.book_id != book_id) dl_queue_.clear();
    book_dl_ = {book_id, static_cast<int>(book->chapters.size()), offline_chapters(*book), true};
    QueueChapters(book_id, 0, book_dl_.total);
    if (book_dl_.done >= book_dl_.total) {
        book_dl_.active = false;
        SetNotice(Tr(StrId::BookDownloaded));
    }
    Notify(kDirtyBooks);
}

void AppController::PumpDownloads() {
    if (dl_req_ || dl_queue_.empty() || link_ == NetLink::None || !has_hub()) return;
    std::string book_id = dl_queue_.front().first;
    int ch = dl_queue_.front().second;
    dl_queue_.pop_front();
    if (cache_->Has(CacheKind::Chapter, ChapterKey(book_id, ch))) {
        if (book_dl_.active && book_dl_.book_id == book_id && ++book_dl_.done >= book_dl_.total) {
            book_dl_.active = false;
            SetNotice(Tr(StrId::BookDownloaded));
            Notify(kDirtyBooks);
        }
        return PumpDownloads();
    }
    auto finish = [this](bool ok) {
        book_dl_.active = false;
        if (!ok) {
            SetNotice(Tr(StrId::BookTooBig));
        } else {
            // Budget voll: der Speicher hat ältere Kapitel dieses Buchs schon wieder verdrängt
            for (const BookInfo& b : books_)
                if (b.id == book_dl_.book_id) ok = offline_chapters(b) >= book_dl_.total;
            SetNotice(Tr(ok ? StrId::BookDownloaded : StrId::BookTooBig));
        }
        Notify(kDirtyBooks);
    };
    FetchReq(HubRequest("GET", "/api/books/" + UrlEncode(book_id) + "/chapter/" + std::to_string(ch)), 4u << 20,
             [this, book_id, ch, finish](const HttpHead& h, HttpError e, std::string& resp) {
                 bool mine = book_dl_.active && book_dl_.book_id == book_id;
                 if (e != HttpError::None || h.status != 200) {
                     if (mine) {  // ohne Netz abgebrochen: der Rest kommt beim nächsten „Für offline laden“
                         dl_queue_.clear();
                         book_dl_.active = false;
                         if (!IsOfflineError(h.status, e)) HandleHttpFailure(h.status, e, resp, StrId::BooksMissing);
                         Notify(kDirtyBooks);
                     }
                     return;
                 }
                 bool stored = cache_->Put(CacheKind::Chapter, ChapterKey(book_id, ch), resp, p_.system.UnixSeconds());
                 if (!mine) return;
                 if (!stored) {
                     dl_queue_.clear();
                     finish(false);
                     return;
                 }
                 ++book_dl_.done;
                 if (book_dl_.done >= book_dl_.total) finish(true);
                 else Notify(kDirtyBooks);
             }, &dl_req_);
}

}  // namespace owui
