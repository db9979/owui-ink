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

// ---------------------------------------------------------------- Notizen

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

bool AppController::IsNotePrefix(std::string_view t, std::string* rest) {
    while (!t.empty() && t.front() == ' ') t.remove_prefix(1);
    for (std::string_view p : {"notiz", "note"}) {
        if (t.size() <= p.size()) continue;
        bool same = true;
        for (size_t i = 0; i < p.size() && same; ++i) same = (t[i] | 0x20) == p[i];
        if (!same) continue;
        std::string_view r = t.substr(p.size());
        if (r.empty() || (r.front() != ':' && r.front() != ',')) continue;
        r.remove_prefix(1);
        while (!r.empty() && r.front() == ' ') r.remove_prefix(1);
        if (r.empty()) return false;
        if (rest) {
            *rest = std::string(r);
            // Spracherkennung schreibt klein weiter: ersten Buchstaben groß
            if (!rest->empty() && (*rest)[0] >= 'a' && (*rest)[0] <= 'z') (*rest)[0] = char((*rest)[0] - 32);
        }
        return true;
    }
    return false;
}

size_t AppController::notes_queued() const {
    return ParseNoteList(p_.storage.Get("notes_q", "")).size();
}

void AppController::QueueNote(const std::string& id, const std::string& title, const std::string& md) {
    auto q = ParseNoteList(p_.storage.Get("notes_q", ""));
    std::string key = id.empty() ? "local-" + NewId() : id;
    bool replaced = false;
    for (auto& n : q)
        if (n.id == key) { n.title = title; n.md = md; replaced = true; }
    if (!replaced) {
        NoteSummary n;
        n.id = key;
        n.title = title;
        n.md = md;
        n.updated_at = p_.system.UnixSeconds();
        q.push_back(std::move(n));
    }
    while (q.size() > 20) q.erase(q.begin());  // Speicher schonen: älteste zuerst opfern
    p_.storage.Set("notes_q", SerializeNotes(q));
}

void AppController::FlushNotes() {
    if (notes_flushing_ || link_ == NetLink::None) return;
    auto q = ParseNoteList(p_.storage.Get("notes_q", ""));
    if (q.empty()) return;
    const NoteSummary n = q.front();
    bool is_new = n.id.rfind("local-", 0) == 0;
    notes_flushing_ = true;
    Fetch("POST", is_new ? "/api/v1/notes/create" : "/api/v1/notes/" + n.id + "/update", BuildNoteSave(n.title, n.md),
          1u << 16, [this, n](const HttpHead& h, HttpError e, std::string&) {
              notes_flushing_ = false;
              if (e != HttpError::None || h.status >= 500) return;  // später erneut
              // übertragen (oder vom Server abgelehnt: nicht endlos wiederholen)
              auto q = ParseNoteList(p_.storage.Get("notes_q", ""));
              q.erase(std::remove_if(q.begin(), q.end(), [&](const NoteSummary& x) { return x.id == n.id; }), q.end());
              p_.storage.Set("notes_q", q.empty() ? "" : SerializeNotes(q));
              if (!q.empty()) FlushNotes();
              else LoadNotes();
          });
}

void AppController::LoadNotes() {
    if (notes_req_) p_.http.Cancel(notes_req_);
    notes_req_ = 0;
    FlushNotes();
    std::string path = note_query_.empty() ? "/api/v1/notes/?page=1"
                                           : "/api/v1/notes/search?query=" + UrlEncode(note_query_) + "&page=1";
    Fetch("GET", path, {}, 1u << 20, [this](const HttpHead& h, HttpError e, std::string& resp) {
        if (e != HttpError::None || h.status != 200 || !IsJsonContentType(h.content_type)) {
            HandleHttpFailure(h.status, e, resp, StrId::NotesMissing);
            Notify(kDirtyNotes);
            return;
        }
        auto list = ParseNoteList(resp);
        // angepinnte zuerst, sonst neueste zuerst
        std::stable_sort(list.begin(), list.end(), [](const NoteSummary& a, const NoteSummary& b) {
            if (a.pinned != b.pinned) return a.pinned;
            return a.updated_at > b.updated_at;
        });
        notes_ = std::move(list);
        Notify(kDirtyNotes);
    }, &notes_req_);
    Notify(kDirtyNotes);
}

void AppController::SearchNotes(std::string query) {
    size_t a = query.find_first_not_of(" \t\n");
    size_t b = query.find_last_not_of(" \t\n");
    query = a == std::string::npos ? std::string() : query.substr(a, b - a + 1);
    if (query.size() > 200) query.resize(200);
    note_query_ = std::move(query);
    notes_.clear();
    LoadNotes();
}

void AppController::OpenNote(const std::string& id) {
    if (note_req_) p_.http.Cancel(note_req_);
    open_note_id_ = id;
    open_note_.reset();
    for (const auto& n : notes_)  // gekürzte Fassung sofort zeigen
        if (n.id == id) open_note_ = n;
    Fetch("GET", "/api/v1/notes/" + id, {}, 4u << 20, [this, id](const HttpHead& h, HttpError e, std::string& resp) {
        if (open_note_id_ != id) return;
        if (e != HttpError::None || h.status != 200 || !IsJsonContentType(h.content_type)) {
            HandleHttpFailure(h.status, e, resp, StrId::NotesMissing);
            Notify(kDirtyNotes);
            return;
        }
        if (auto n = ParseNote(resp)) open_note_ = std::move(*n);
        Notify(kDirtyNotes);
    }, &note_req_);
    Notify(kDirtyNotes);
}

void AppController::SaveNote(const std::string& id, std::string title, std::string md) {
    while (!md.empty() && (md.back() == ' ' || md.back() == '\n')) md.pop_back();
    if (md.empty()) return;
    if (title.empty()) title = NoteTitleFrom(md);
    // sofort in der Liste zeigen
    NoteSummary local;
    local.id = id;
    local.title = title;
    local.md = md;
    local.updated_at = p_.system.UnixSeconds();
    if (!id.empty()) {
        for (auto& n : notes_)
            if (n.id == id) { local.pinned = n.pinned; n = local; }
        if (open_note_ && open_note_->id == id) open_note_ = local;
    }
    if (link_ == NetLink::None) {
        QueueNote(id, title, md);
        SetNotice(Tr(StrId::NoteQueued));
        Notify(kDirtyNotes);
        return;
    }
    std::string path = id.empty() ? "/api/v1/notes/create" : "/api/v1/notes/" + id + "/update";
    Fetch("POST", path, BuildNoteSave(title, md), 1u << 20,
          [this, id, title, md](const HttpHead& h, HttpError e, std::string& resp) {
              if (e != HttpError::None || h.status >= 500) {
                  QueueNote(id, title, md);
                  SetNotice(Tr(StrId::NoteQueued));
                  return;
              }
              if (h.status != 200) {
                  HandleHttpFailure(h.status, e, resp, StrId::NotesMissing);
                  return;
              }
              if (auto n = ParseNote(resp)) {
                  if (id.empty() && title == Tr(StrId::VocabNote)) p_.storage.Set("vocab_id", n->id);  // Vokabeln
                  bool found = false;
                  for (auto& x : notes_)
                      if (x.id == n->id) { x = *n; found = true; }
                  if (!found) notes_.insert(notes_.begin(), *n);
                  if (open_note_ && (open_note_->id == n->id || open_note_->id.empty())) open_note_ = *n;
              }
              SetNotice(Tr(StrId::NoteSaved));
              Notify(kDirtyNotes);
          });
}

void AppController::DeleteNote(const std::string& id) {
    if (id.rfind("local-", 0) == 0) {  // noch nicht übertragen
        auto q = ParseNoteList(p_.storage.Get("notes_q", ""));
        q.erase(std::remove_if(q.begin(), q.end(), [&](const NoteSummary& x) { return x.id == id; }), q.end());
        p_.storage.Set("notes_q", q.empty() ? "" : SerializeNotes(q));
        Notify(kDirtyNotes);
        return;
    }
    Fetch("DELETE", "/api/v1/notes/" + id + "/delete", {}, 1u << 16,
          [this, id](const HttpHead& h, HttpError e, std::string& resp) {
              if (e != HttpError::None || h.status != 200) {
                  HandleHttpFailure(h.status, e, resp, StrId::RequestFailed);
                  return;
              }
              notes_.erase(std::remove_if(notes_.begin(), notes_.end(), [&](const NoteSummary& n) { return n.id == id; }),
                           notes_.end());
              if (open_note_ && open_note_->id == id) CloseNote();
              Notify(kDirtyNotes);
          });
}

void AppController::TogglePinNote(const std::string& id) {
    Fetch("POST", "/api/v1/notes/" + id + "/pin", {}, 1u << 20,
          [this, id](const HttpHead& h, HttpError e, std::string& resp) {
              if (e != HttpError::None || h.status != 200) {
                  HandleHttpFailure(h.status, e, resp, StrId::RequestFailed);
                  return;
              }
              auto n = ParseNote(resp);
              for (auto& x : notes_)
                  if (x.id == id) x.pinned = n ? n->pinned : !x.pinned;
              std::stable_sort(notes_.begin(), notes_.end(), [](const NoteSummary& a, const NoteSummary& b) {
                  if (a.pinned != b.pinned) return a.pinned;
                  return a.updated_at > b.updated_at;
              });
              Notify(kDirtyNotes);
          });
}

// ---------------------------------------------------------------- Foto vom Handy, Bücher

void AppController::CheckPhoto() {
    if (!has_hub() || photo_req_ || link_ == NetLink::None) return;
    photo_due_ = p_.system.NowMs() + 10000;
    FetchReq(HubRequest("GET", "/api/device/photo"), 8u << 20, [this](const HttpHead& h, HttpError e, std::string& resp) {
        if (e != HttpError::None || h.status != 200 || !IsJsonContentType(h.content_type)) return;
        auto p = ParseHubPhoto(resp);
        if (!p || p->id == photo_dropped_) {
            if (!p && photo_) { photo_.reset(); Notify(kDirtyPhoto); }  // am Handy gelöscht
            return;
        }
        if (photo_ && photo_->id == p->id) return;
        photo_ = std::move(p);
        Notify(kDirtyPhoto);
    }, &photo_req_);
}

void AppController::DropPhoto() {
    if (!photo_) return;
    photo_dropped_ = photo_->id;
    if (has_hub()) FetchReq(HubRequest("DELETE", "/api/device/photo?id=" + UrlEncode(photo_->id)), 1u << 12,
                            [](const HttpHead&, HttpError, std::string&) {});
    photo_.reset();
    Notify(kDirtyPhoto);
}

void AppController::LoadBooks() {
    if (!has_hub()) {
        books_.clear();
        Notify(kDirtyBooks);
        return;
    }
    if (books_req_) p_.http.Cancel(books_req_);
    books_req_ = 0;
    FetchReq(HubRequest("GET", "/api/books"), 1u << 20, [this](const HttpHead& h, HttpError e, std::string& resp) {
        if (e != HttpError::None || h.status != 200 || !IsJsonContentType(h.content_type)) {
            std::string raw;
            int64_t saved = 0;
            if (IsOfflineError(h.status, e) && cache_->Get(CacheKind::Lists, "books", raw, &saved)) {
                // ohne Hub: gespeicherte Liste (die Bibliothek markiert, was offline lesbar ist)
                books_ = ParseBookList(raw);
                book_folders_ = ParseBookFolders(raw);
                books_offline_ = saved;
                NoticeOffline(saved);
            } else {
                HandleHttpFailure(h.status, e, resp, StrId::BooksMissing);
            }
            Notify(kDirtyBooks);
            return;
        }
        std::vector<BookInfo> fresh = ParseBookList(resp);
        // Buch im Hub neu aufbereitet (Darstellung, Kapitelzahl): gespeicherte Kapitel passen nicht mehr
        for (const BookInfo& o : books_)
            for (const BookInfo& n : fresh)
                if (o.id == n.id && (o.mode != n.mode || o.chapters.size() != n.chapters.size()))
                    for (size_t i = 0; i < o.chapters.size(); ++i)
                        cache_->Drop(CacheKind::Chapter, ChapterKey(o.id, static_cast<int>(i)));
        cache_->Put(CacheKind::Lists, "books", resp, p_.system.UnixSeconds());
        books_offline_ = 0;
        // Darstellung im Hub umgestellt (Text ↔ Seiten): das gemerkte Kapitel passt nicht mehr
        for (const BookInfo& o : books_)
            for (const BookInfo& n : fresh)
                if (o.id == n.id && o.id == chapter_.book_id && (o.mode != n.mode || o.chapters.size() != n.chapters.size())) {
                    if (chapter_req_) p_.http.Cancel(chapter_req_);
                    chapter_req_ = 0;
                    chapter_ = Chapter{};
                }
        books_ = std::move(fresh);
        book_folders_ = ParseBookFolders(resp);
        Notify(kDirtyBooks);
    }, &books_req_);
    Notify(kDirtyBooks);
}

void AppController::OpenChapter(const std::string& book_id, int chapter) {
    if (chapter_.book_id == book_id && chapter_.index == chapter && !chapter_.failed && (chapter_.loading || !chapter_.text.empty()))
        return;
    if (chapter_req_) p_.http.Cancel(chapter_req_);
    chapter_req_ = 0;
    chapter_ = {book_id, chapter, {}, true, false};
    bool prefetch = link_ == NetLink::Wifi && !policy_.saving && policy_.background_sync;
    if (std::string text; cache_->Get(CacheKind::Chapter, ChapterKey(book_id, chapter), text)) {
        // Kapitel ändern sich bei gleicher Buch-ID nicht: sofort aus dem Speicher, auch mit Netz
        chapter_.loading = false;
        chapter_.text = std::move(text);
        if (prefetch) QueueChapters(book_id, chapter + 1, 2);
        Notify(kDirtyBooks);
        return;
    }
    FetchReq(HubRequest("GET", "/api/books/" + UrlEncode(book_id) + "/chapter/" + std::to_string(chapter)), 4u << 20,
             [this, book_id, chapter](const HttpHead& h, HttpError e, std::string& resp) {
                 if (chapter_.book_id != book_id || chapter_.index != chapter) return;
                 chapter_.loading = false;
                 if (e != HttpError::None || h.status != 200) {
                     chapter_.failed = true;
                     HandleHttpFailure(h.status, e, resp, StrId::BooksMissing);
                 } else {
                     cache_->Put(CacheKind::Chapter, ChapterKey(book_id, chapter), resp, p_.system.UnixSeconds());
                     chapter_.text = std::move(resp);
                     if (link_ == NetLink::Wifi && !policy_.saving && policy_.background_sync)
                         QueueChapters(book_id, chapter + 1, 2);  // weiterlesen geht auch ohne Netz
                 }
                 Notify(kDirtyBooks);
             }, &chapter_req_);
    Notify(kDirtyBooks);
}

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

namespace owui {

// ---------------------------------------------------------------- Erinnerungen

void AppController::SaveReminders() {
    p_.storage.Set("reminders", reminders_.items().empty() && reminders_.deleted().empty() ? "" : reminders_.Serialize());
    rem_sync_due_ = 0;  // bald mit dem Hub abgleichen
    Notify(kDirtyReminders);
}

void AppController::AddReminder(int64_t at, std::string text) {
    reminders_.Add(at, std::move(text), "r-" + NewId().substr(0, 13));
    SaveReminders();
    std::string when = ReminderWhen(at, p_.system.UnixSeconds());
    char buf[96];
    std::snprintf(buf, sizeof buf, Tr(StrId::ReminderSaved), when.c_str());
    SetNotice(buf);
}

void AppController::DoneReminder(const std::string& id) {
    if (reminders_.Remove(id)) SaveReminders();
    if (reminder_fired_ == id) reminder_fired_.clear();
}

void AppController::SnoozeReminder(const std::string& id, int min) {
    if (reminders_.Snooze(id, p_.system.UnixSeconds() + static_cast<int64_t>(min) * 60)) SaveReminders();
    if (reminder_fired_ == id) reminder_fired_.clear();
}

const Reminder* AppController::due_reminder() const {
    int64_t now = p_.system.UnixSeconds();
    return ClockValid(now) ? reminders_.Due(now) : nullptr;
}

void AppController::TickReminders(int64_t now_ms) {
    if (const Reminder* r = due_reminder(); r && r->id != reminder_fired_) {
        reminder_fired_ = r->id;
        for (int i = 0; i < 3; ++i) p_.system.Haptic(2);  // auch im Standby spürbar
        Notify(kDirtyReminders);
    }
    if (has_hub() && link_ != NetLink::None && !rem_sync_busy_ && now_ms >= rem_sync_due_) SyncReminders();
}

void AppController::SyncReminders() {
    if (!has_hub() || rem_sync_busy_) return;
    rem_sync_busy_ = true;
    rem_sync_due_ = now_ + 5 * 60 * 1000;
    HubCall("GET", "/api/device/reminders", {}, [this](int st, std::string& body) {
        int64_t rev = 0;
        std::vector<Reminder> hub;
        if (st != 200 || !ParseHubReminders(body, &rev, &hub)) {
            rem_sync_busy_ = false;  // ältere Hubs kennen den Endpunkt nicht: still später
            return;
        }
        int64_t known = std::atoll(p_.storage.Get("rem_rev", "0").c_str());
        bool local = reminders_.dirty();
        if (rev == known && !local) {
            rem_sync_busy_ = false;
            return;
        }
        std::vector<std::string> gone = reminders_.deleted();
        reminders_.MergeHub(hub);
        p_.storage.Set("reminders", reminders_.items().empty() ? "" : reminders_.Serialize());
        Notify(kDirtyReminders);
        if (!local) {
            p_.storage.Set("rem_rev", std::to_string(rev));
            rem_sync_busy_ = false;
            return;
        }
        // base_rev: hat sich im Hub inzwischen etwas geändert, lehnt er ab (409) und der nächste Abgleich führt zusammen
        std::string put = "{\"base_rev\":" + std::to_string(rev) + ",\"items\":" + reminders_.ItemsJson() + "}";
        HubCall("PUT", "/api/device/reminders", std::move(put), [this, gone](int st2, std::string& b2) {
            rem_sync_busy_ = false;
            int64_t r2 = 0;
            std::vector<Reminder> ignore;
            if (st2 == 200 && ParseHubReminders(b2, &r2, &ignore)) {
                p_.storage.Set("rem_rev", std::to_string(r2));
            } else {
                // nicht angekommen: eigene Änderungen gelten weiter als offen (alles wieder „neu“)
                for (const auto& r : reminders_.items()) reminders_.Snooze(r.id, r.at);
                for (const auto& id : gone) reminders_.MarkDeleted(id);
                p_.storage.Set("reminders", reminders_.Serialize());
                if (st2 == 409) rem_sync_due_ = now_ + 2000;
            }
        });
    });
}

// ---------------------------------------------------------------- Wörterbuch

void AppController::LookupWord(std::string word, std::string sentence) {
    if (lookup_req_) p_.http.Cancel(lookup_req_);
    lookup_req_ = 0;
    lookup_ = Lookup{};
    lookup_.word = std::move(word);
    lookup_.sentence = sentence.size() > 600 ? sentence.substr(0, 600) : std::move(sentence);
    lookup_.open = true;
    const ModelInfo* m = current_model();
    if (link_ == NetLink::None || !m) {
        lookup_.offline = link_ == NetLink::None;
        lookup_.failed = !lookup_.offline;
        Notify(kDirtyLookup);
        return;
    }
    lookup_.busy = true;
    bool de = cfg_.lang == UiLang::De;
    std::string q = de ? "Erkläre kurz das Wort „" + lookup_.word + "“ in diesem Satz: „" + lookup_.sentence +
                             "“\nHöchstens drei kurze Sätze: Bedeutung hier, Grundform, und wenn es kein deutsches "
                             "Wort ist, die deutsche Übersetzung. Ohne Einleitung, ohne Markdown."
                       : "Briefly explain the word \"" + lookup_.word + "\" in this sentence: \"" + lookup_.sentence +
                             "\"\nAt most three short sentences: meaning here, base form, and if it is not an English "
                             "word, the English translation. No preamble, no markdown.";
    ChatRequestOptions o;
    o.model = m->id;
    o.stream = false;
    o.language = de ? "de" : "en";
    o.messages.push_back({"user", q});
    Fetch("POST", "/api/chat/completions", BuildChatRequest(o), 1u << 16,
          [this](const HttpHead& h, HttpError e, std::string& resp) {
              lookup_req_ = 0;
              lookup_.busy = false;
              std::optional<std::string> t;
              if (e == HttpError::None && h.status == 200) t = ParseCompletionText(resp);
              if (t) {
                  std::string x = *t;
                  size_t th = x.find("</think>");  // Denkmodelle: nur die Antwort
                  if (th != std::string::npos) x = x.substr(th + 8);
                  while (!x.empty() && (x.front() == ' ' || x.front() == '\n')) x.erase(0, 1);
                  while (!x.empty() && (x.back() == ' ' || x.back() == '\n')) x.pop_back();
                  lookup_.text = x;
              }
              lookup_.failed = lookup_.text.empty();
              lookup_.offline = lookup_.failed && e != HttpError::None && link_ == NetLink::None;
              Notify(kDirtyLookup);
          },
          &lookup_req_);
    Notify(kDirtyLookup);
}

void AppController::CloseLookup() {
    if (lookup_req_) p_.http.Cancel(lookup_req_);
    lookup_req_ = 0;
    lookup_ = Lookup{};
    Notify(kDirtyLookup);
}

void AppController::SaveVocab() {
    if (!lookup_.open || lookup_.text.empty() || lookup_.saved) return;
    std::string line = "- **" + lookup_.word + "** – " + lookup_.text;
    for (char& ch : line) if (ch == '\n') ch = ' ';
    // Liste lokal führen (das Gerät schreibt die Notiz), neueste unten, höchstens ~16 KB
    std::string md = p_.storage.Get("vocab", "");
    md += line + "\n";
    while (md.size() > 16000) {
        size_t nl = md.find('\n');
        if (nl == std::string::npos) break;
        md.erase(0, nl + 1);
    }
    p_.storage.Set("vocab", md);
    lookup_.saved = true;
    SaveNote(p_.storage.Get("vocab_id", ""), Tr(StrId::VocabNote), md);
    Notify(kDirtyLookup);
}

// ---------------------------------------------------------------- Hörbuch

namespace {
// Vorlesetext eines Blocks (wie SpeakableText im Reader): ohne Code, Bilder, Linien; mit Satzende
std::string BlockSpeech(const MdBlock& b) {
    if (b.type == MdBlockType::Code || b.type == MdBlockType::Image || b.type == MdBlockType::Rule) return {};
    std::string t;
    for (const auto& sp : b.spans) t += sp.text;
    if (t.empty()) return t;
    char last = t.back();
    if (last != '.' && last != '!' && last != '?' && last != ':') t += '.';
    return t;
}
}  // namespace

bool AppController::ReadBook(const std::string& book_id, int chapter, int from_block) {
    if (link_ == NetLink::None) {
        SetNotice(Tr(StrId::NeedsNetwork));
        return false;
    }
    // gewählter Timer bleibt und zählt ab jetzt (auch wenn er vor dem Start gewählt wurde)
    int timer = book_.timer_min;
    int64_t end = timer > 0 ? p_.system.NowMs() + static_cast<int64_t>(timer) * 60000 : 0;
    book_ = Audiobook{};
    book_.book_id = book_id;
    book_.chapter = chapter;
    book_.block = from_block;
    book_.active = true;
    book_.timer_min = timer;
    book_.timer_end = end;
    OpenChapter(book_id, chapter);
    if (chapter_.loading) book_.loading = true;
    else StartBookChapter(from_block);
    Notify(kDirtyAudiobook | kDirtyState);
    return true;
}

void AppController::StartBookChapter(int from_block) {
    if (fsm_.state() != ConvState::Idle && fsm_.state() != ConvState::Error) Cancel();
    AbortTurn();
    error_.reset();
    book_.loading = false;
    book_played_.clear();
    turn_start_ = p_.system.NowMs();
    speech_this_turn_ = true;
    read_aloud_ = true;
    splitter_.Reset();
    auto blocks = ParseMarkdownBlocks(chapter_.text);
    for (size_t i = from_block > 0 ? static_cast<size_t>(from_block) : 0; i < blocks.size(); ++i) {
        std::string t = BlockSpeech(blocks[i]);
        if (t.empty()) continue;
        tag_block_ = static_cast<int>(i);
        splitter_.Feed(t);
        splitter_.Flush();
    }
    tag_block_ = -1;  // leeres Kapitel: TickBook geht gleich weiter
}

void AppController::StopBook() {
    if (!book_.active) return;
    book_.active = false;
    book_.loading = book_.stopping = false;
    if (read_aloud_) AbortTurn();
    SetNotice(Tr(StrId::ListeningStopped));
    Notify(kDirtyAudiobook | kDirtyState);
}

void AppController::SetBookTimer(int minutes) {
    book_.timer_min = minutes;
    book_.timer_end = minutes > 0 ? p_.system.NowMs() + static_cast<int64_t>(minutes) * 60000 : 0;
    book_.stopping = false;
    Notify(kDirtyAudiobook);
}

int AppController::book_minutes_left() const {
    if (book_.timer_min <= 0) return -1;
    int64_t left = book_.timer_end - p_.system.NowMs();
    return left <= 0 ? 0 : static_cast<int>((left + 59999) / 60000);
}

void AppController::TickBook() {
    if (int left = book_minutes_left(); left != book_last_left_) {
        book_last_left_ = left;
        Notify(kDirtyAudiobook);  // „noch N min“
    }
    // Wo sind wir? Der älteste noch nicht fertig gespielte Clip
    size_t pending = p_.audio_out.Pending();
    if (!book_.loading && !book_played_.empty() && book_played_.size() >= pending) {
        int b = pending > 0 ? book_played_[book_played_.size() - pending] : book_played_.back();
        if (b >= 0 && b != book_.block) {
            book_.block = b;
            p_.storage.Set("listen:" + book_.book_id, std::to_string(book_.chapter) + ":" + std::to_string(b));
            Notify(kDirtyAudiobook);
        }
    }
    // Timer abgelaufen: nichts Neues mehr anfordern, was schon klingt, läuft aus
    if (book_.timer_min > 0 && !book_.stopping && p_.system.NowMs() >= book_.timer_end) {
        book_.stopping = true;
        for (size_t i = next_play_; i < tts_.size(); ++i)
            if (tts_[i].req && !tts_[i].done) p_.http.Cancel(tts_[i].req);
        tts_.resize(next_play_);
        Notify(kDirtyAudiobook);
    }
    if (book_.loading) {  // nächstes Kapitel kommt
        if (chapter_.book_id != book_.book_id || chapter_.index != book_.chapter) { StopBook(); return; }
        if (chapter_.failed) { StopBook(); return; }
        if (!chapter_.loading) StartBookChapter(book_.block > 0 ? book_.block : 0);
        return;
    }
    if (!read_aloud_) {  // vom Nutzer unterbrochen (Sprechtaste, anderes Vorlesen, Abbruch)
        book_.active = false;
        Notify(kDirtyAudiobook | kDirtyState);
        return;
    }
    if (!speech_this_turn_) { StopBook(); return; }  // Sprachausgabe fehlt: nicht durch die Kapitel rasen
    if (next_play_ < tts_.size() || p_.audio_out.Busy()) return;  // Kapitel läuft noch
    // Kapitel zu Ende
    if (book_.stopping || book_.timer_min < 0) { StopBook(); return; }
    int chapters = 0;
    for (const auto& b : books_)
        if (b.id == book_.book_id) chapters = static_cast<int>(b.chapters.size());
    if (chapters > 0 && book_.chapter + 1 >= chapters) { StopBook(); return; }
    read_aloud_ = false;
    tts_.clear();
    next_play_ = 0;
    book_played_.clear();
    ++book_.chapter;
    book_.block = 0;
    book_.loading = true;
    p_.storage.Set("listen:" + book_.book_id, std::to_string(book_.chapter) + ":0");
    OpenChapter(book_.book_id, book_.chapter);
    Notify(kDirtyAudiobook);
}

}  // namespace owui

