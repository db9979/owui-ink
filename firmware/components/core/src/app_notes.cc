// SPDX-License-Identifier: MIT
// Notizen (OpenWebUI Notes): „Notiz: …“, Liste, Suche, Speichern, Offline-Warteschlange. Teil von AppController (aus app_controller.cc ausgelagert).
#include "owui/app_controller.h"
#include "owui/hub_sync.h"
#include "owui/markdown_blocks.h"
#include "owui/markdown_media.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace owui {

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

}  // namespace owui
