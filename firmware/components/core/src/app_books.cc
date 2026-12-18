// SPDX-License-Identifier: MIT
// Foto vom Handy, Bücher, Wörterbuch im Reader und Hörbuch. Teil von AppController (aus app_controller.cc ausgelagert).
#include "owui/app_controller.h"
#include "owui/hub_sync.h"
#include "owui/markdown_blocks.h"
#include "owui/markdown_media.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace owui {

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
