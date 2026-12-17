// SPDX-License-Identifier: MIT
#include "owui/reminders.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>

#include "cJSON.h"

namespace owui {
namespace {

std::string Lower(std::string_view s) {
    std::string o(s);
    for (char& c : o)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return o;
}

struct Tok {
    std::string word;  // klein, ohne Satzzeichen am Rand
    size_t begin, end; // Lage im Originaltext
};

std::vector<Tok> Tokens(std::string_view s) {
    std::vector<Tok> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n')) ++i;
        size_t b = i;
        while (i < s.size() && s[i] != ' ' && s[i] != '\t' && s[i] != '\n') ++i;
        if (i == b) break;
        std::string w = Lower(s.substr(b, i - b));
        while (!w.empty() && std::strchr(",.!?;", w.back())) w.pop_back();
        out.push_back({w, b, i});
    }
    return out;
}

int NumberWord(const std::string& w) {
    if (!w.empty() && std::all_of(w.begin(), w.end(), [](char c) { return c >= '0' && c <= '9'; }) && w.size() <= 4)
        return std::atoi(w.c_str());
    static const std::pair<const char*, int> kWords[] = {
        {"ein", 1}, {"eine", 1}, {"einer", 1}, {"einem", 1}, {"einen", 1}, {"a", 1}, {"an", 1}, {"one", 1},
        {"zwei", 2}, {"two", 2}, {"drei", 3}, {"three", 3}, {"vier", 4}, {"four", 4}, {"fünf", 5}, {"five", 5},
        {"zehn", 10}, {"ten", 10}, {"fünfzehn", 15}, {"fifteen", 15}, {"zwanzig", 20}, {"twenty", 20},
        {"dreißig", 30}, {"thirty", 30}, {"vierzig", 40}, {"fünfundvierzig", 45}};
    for (auto& [k, v] : kWords)
        if (w == k) return v;
    return -1;
}

int UnitMinutes(const std::string& w) {
    static const char* kMin[] = {"min", "minute", "minuten", "minutes", "mins"};
    static const char* kHour[] = {"h", "std", "stunde", "stunden", "hour", "hours", "hr", "hrs"};
    for (const char* m : kMin) if (w == m) return 1;
    for (const char* h : kHour) if (w == h) return 60;
    return 0;
}

// "17", "17:30", "17.30", "5pm", "5:30pm" → Stunde/Minute
bool ParseClock(const std::string& w, int* h, int* m, bool* has_ampm, bool* pm) {
    std::string s = w;
    *has_ampm = false;
    if (s.size() > 2 && (s.compare(s.size() - 2, 2, "pm") == 0 || s.compare(s.size() - 2, 2, "am") == 0)) {
        *has_ampm = true;
        *pm = s[s.size() - 2] == 'p';
        s.resize(s.size() - 2);
    }
    size_t sep = s.find_first_of(":.");
    std::string hs = s.substr(0, sep), ms = sep == std::string::npos ? "" : s.substr(sep + 1);
    auto digits = [](const std::string& x) {
        return !x.empty() && x.size() <= 2 && std::all_of(x.begin(), x.end(), [](char c) { return c >= '0' && c <= '9'; });
    };
    if (!digits(hs) || (!ms.empty() && !digits(ms))) return false;
    *h = std::atoi(hs.c_str());
    *m = ms.empty() ? 0 : std::atoi(ms.c_str());
    return *h <= 24 && *m < 60;
}

int64_t AtLocal(int64_t now, int day_offset, int h, int m) {
    std::time_t t = static_cast<std::time_t>(now);
    std::tm tm{};
    localtime_r(&t, &tm);
    tm.tm_mday += day_offset;
    tm.tm_hour = h;
    tm.tm_min = m;
    tm.tm_sec = 0;
    tm.tm_isdst = -1;
    return static_cast<int64_t>(std::mktime(&tm));
}

std::string Escape(std::string_view t) {
    std::string o;
    for (char c : t) {
        if (c == '\\') o += "\\\\";
        else if (c == '\n') o += "\\n";
        else if (c == '\t') o += "\\t";
        else o += c;
    }
    return o;
}

std::string Unescape(std::string_view t) {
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

struct JsonDel { void operator()(cJSON* j) const { cJSON_Delete(j); } };

}  // namespace

std::optional<ParsedReminder> ParseReminder(std::string_view text, int64_t now) {
    std::vector<Tok> t = Tokens(text);
    // Anfang: „Erinnere mich“, „Erinner mich“, „Bitte erinnere mich“, „Remind me“
    size_t i = 0;
    if (i < t.size() && (t[i].word == "bitte" || t[i].word == "please")) ++i;
    if (i + 1 >= t.size()) return std::nullopt;
    bool de = (t[i].word == "erinnere" || t[i].word == "erinner") && t[i + 1].word == "mich";
    bool en = t[i].word == "remind" && t[i + 1].word == "me";
    if (!de && !en) return std::nullopt;
    i += 2;
    std::vector<bool> used(t.size(), false);
    int delta_min = -1, day = 0, hour = -1, minute = 0;
    bool any_day = false;
    for (size_t k = i; k < t.size(); ++k) {
        const std::string& w = t[k].word;
        if (w == "in" && k + 2 < t.size()) {
            // „in einer halben Stunde“ / „in half an hour“
            if ((t[k + 1].word == "einer" && t[k + 2].word == "halben" && k + 3 < t.size() &&
                 UnitMinutes(t[k + 3].word) == 60)) {
                delta_min = 30;
                used[k] = used[k + 1] = used[k + 2] = used[k + 3] = true;
                k += 3;
                continue;
            }
            if (t[k + 1].word == "half" && t[k + 2].word == "an" && k + 3 < t.size() && t[k + 3].word == "hour") {
                delta_min = 30;
                used[k] = used[k + 1] = used[k + 2] = used[k + 3] = true;
                k += 3;
                continue;
            }
            int n = NumberWord(t[k + 1].word);
            int u = UnitMinutes(t[k + 2].word);
            if (n > 0 && u > 0) {
                delta_min = n * u;
                used[k] = used[k + 1] = used[k + 2] = true;
                k += 2;
                continue;
            }
        }
        if (w == "morgen" || w == "tomorrow") { day = 1; any_day = true; used[k] = true; continue; }
        if (w == "übermorgen") { day = 2; any_day = true; used[k] = true; continue; }
        if (w == "heute" || w == "today") { any_day = true; used[k] = true; continue; }
        if ((w == "um" || w == "at" || w == "gegen") && k + 1 < t.size()) {
            int h, m;
            bool ampm, pm = false;
            if (ParseClock(t[k + 1].word, &h, &m, &ampm, &pm)) {
                size_t last = k + 1;
                if (!ampm && last + 1 < t.size() && (t[last + 1].word == "pm" || t[last + 1].word == "am")) {
                    ampm = true;
                    pm = t[last + 1].word == "pm";
                    ++last;
                }
                if (last + 1 < t.size() && t[last + 1].word == "uhr") {
                    ++last;
                    const std::string nx = last + 1 < t.size() ? t[last + 1].word : "";
                    bool num = !nx.empty() && nx.size() <= 2 && std::all_of(nx.begin(), nx.end(), [](char c) { return c >= '0' && c <= '9'; });
                    if (m == 0 && num && std::atoi(nx.c_str()) < 60) { m = std::atoi(nx.c_str()); ++last; }  // „17 Uhr 30“
                }
                if (ampm) {
                    if (h > 12) continue;
                    if (pm && h < 12) h += 12;
                    if (!pm && h == 12) h = 0;
                }
                if (h == 24) h = 0;
                hour = h;
                minute = m;
                for (size_t x = k; x <= last; ++x) used[x] = true;
                k = last;
                continue;
            }
        }
    }
    ParsedReminder r;
    if (delta_min > 0) {
        r.at = now + static_cast<int64_t>(delta_min) * 60;
    } else if (hour >= 0) {
        r.at = AtLocal(now, day, hour, minute);
        if (!any_day && r.at <= now) r.at = AtLocal(now, 1, hour, minute);  // schon vorbei: morgen
    } else if (any_day && day > 0) {
        r.at = AtLocal(now, day, 9, 0);  // „morgen“ ohne Uhrzeit: 9 Uhr
    } else {
        return std::nullopt;
    }
    // Text: was übrig bleibt, ohne Füllwörter am Anfang
    std::vector<size_t> rest;
    for (size_t k = i; k < t.size(); ++k)
        if (!used[k]) rest.push_back(k);
    static const char* kFill[] = {"an", "daran", "dass", "to", "about", "that", "bitte", "please", "zu"};
    size_t s = 0;
    while (s < rest.size()) {
        bool fill = false;
        for (const char* f : kFill) fill = fill || t[rest[s]].word == f;
        if (!fill) break;
        ++s;
    }
    std::string out;
    for (size_t k = s; k < rest.size(); ++k) {
        if (!out.empty()) out += ' ';
        out += std::string(text.substr(t[rest[k]].begin, t[rest[k]].end - t[rest[k]].begin));
    }
    while (!out.empty() && std::strchr(" ,.!", out.back())) out.pop_back();
    while (!out.empty() && std::strchr(" ,", out.front())) out.erase(out.begin());
    r.text = out;
    return r;
}

// ---------------------------------------------------------------- Liste

void ReminderList::Sort() {
    std::stable_sort(items_.begin(), items_.end(), [](const Reminder& a, const Reminder& b) { return a.at < b.at; });
}

bool ReminderList::dirty() const {
    if (!deleted_.empty()) return true;
    for (const auto& r : items_)
        if (!r.synced) return true;
    return false;
}

Reminder& ReminderList::Add(int64_t at, std::string text, std::string id) {
    if (items_.size() >= kMax) items_.erase(items_.begin());  // voll: die früheste fällt weg
    items_.push_back({std::move(id), at, std::move(text), false});
    std::string keep = items_.back().id;
    Sort();
    for (auto& r : items_)
        if (r.id == keep) return r;
    return items_.back();
}

bool ReminderList::Remove(const std::string& id) {
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].id != id) continue;
        if (items_[i].synced) deleted_.push_back(id);
        items_.erase(items_.begin() + static_cast<long>(i));
        return true;
    }
    return false;
}

bool ReminderList::Snooze(const std::string& id, int64_t at) {
    for (auto& r : items_) {
        if (r.id != id) continue;
        r.at = at;
        r.synced = false;
        Sort();
        return true;
    }
    return false;
}

const Reminder* ReminderList::Due(int64_t now) const {
    for (const auto& r : items_)
        if (r.at <= now) return &r;
    return nullptr;
}

const Reminder* ReminderList::Next(int64_t now) const {
    for (const auto& r : items_)
        if (r.at > now) return &r;
    return nullptr;
}

std::string ReminderList::Serialize() const {
    std::string out = "r1\n";
    for (const auto& r : items_)
        out += Escape(r.id) + "\t" + std::to_string(r.at) + "\t" + (r.synced ? "1" : "0") + "\t" + Escape(r.text) + "\n";
    for (const auto& d : deleted_) out += "-\t" + Escape(d) + "\n";
    return out;
}

void ReminderList::Parse(std::string_view s) {
    items_.clear();
    deleted_.clear();
    if (s.substr(0, 3) != "r1\n") return;
    size_t a = 3;
    while (a < s.size()) {
        size_t e = s.find('\n', a);
        if (e == std::string_view::npos) e = s.size();
        std::string_view l = s.substr(a, e - a);
        a = e + 1;
        if (l.substr(0, 2) == "-\t") {
            deleted_.push_back(Unescape(l.substr(2)));
            continue;
        }
        size_t t1 = l.find('\t'), t2 = t1 == std::string_view::npos ? t1 : l.find('\t', t1 + 1);
        size_t t3 = t2 == std::string_view::npos ? t2 : l.find('\t', t2 + 1);
        if (t3 == std::string_view::npos) continue;
        Reminder r;
        r.id = Unescape(l.substr(0, t1));
        r.at = std::atoll(std::string(l.substr(t1 + 1, t2 - t1 - 1)).c_str());
        r.synced = l.substr(t2 + 1, t3 - t2 - 1) == "1";
        r.text = Unescape(l.substr(t3 + 1));
        if (!r.id.empty() && r.at > 0 && items_.size() < kMax) items_.push_back(std::move(r));
    }
    Sort();
}

void ReminderList::MergeHub(const std::vector<Reminder>& hub) {
    std::vector<Reminder> out;
    for (const auto& h : hub) {
        if (std::find(deleted_.begin(), deleted_.end(), h.id) != deleted_.end()) continue;  // hier gelöscht
        Reminder r = h;
        for (const auto& l : items_)
            if (l.id == h.id && !l.synced) r = l;  // hier geändert (z. B. geschlummert)
        r.synced = true;
        out.push_back(std::move(r));
    }
    for (const auto& l : items_) {
        bool known = false;
        for (const auto& o : out) known = known || o.id == l.id;
        if (!known && !l.synced) {  // hier neu angelegt
            out.push_back(l);
            out.back().synced = true;
        }
        // synced und im Hub nicht mehr da: dort gelöscht → weg
    }
    items_ = std::move(out);
    if (items_.size() > kMax) items_.resize(kMax);
    deleted_.clear();
    Sort();
}

std::string ReminderList::ItemsJson() const {
    std::unique_ptr<cJSON, JsonDel> arr(cJSON_CreateArray());
    for (const auto& r : items_) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", r.id.c_str());
        cJSON_AddNumberToObject(o, "at", static_cast<double>(r.at));
        cJSON_AddStringToObject(o, "text", r.text.c_str());
        cJSON_AddItemToArray(arr.get(), o);
    }
    char* p = cJSON_PrintUnformatted(arr.get());
    std::string s = p ? p : "[]";
    cJSON_free(p);
    return s;
}

bool ParseHubReminders(std::string_view json, int64_t* rev, std::vector<Reminder>* items) {
    std::unique_ptr<cJSON, JsonDel> j(cJSON_ParseWithLength(json.data(), json.size()));
    const cJSON* r = cJSON_GetObjectItemCaseSensitive(j.get(), "rev");
    const cJSON* arr = cJSON_GetObjectItemCaseSensitive(j.get(), "items");
    if (!cJSON_IsNumber(r) || !cJSON_IsArray(arr)) return false;
    *rev = static_cast<int64_t>(r->valuedouble);
    items->clear();
    const cJSON* it = nullptr;
    cJSON_ArrayForEach(it, arr) {
        const cJSON* id = cJSON_GetObjectItemCaseSensitive(it, "id");
        const cJSON* at = cJSON_GetObjectItemCaseSensitive(it, "at");
        const cJSON* tx = cJSON_GetObjectItemCaseSensitive(it, "text");
        if (!cJSON_IsString(id) || !cJSON_IsNumber(at)) continue;
        Reminder x;
        x.id = id->valuestring;
        x.at = static_cast<int64_t>(at->valuedouble);
        x.text = cJSON_IsString(tx) ? tx->valuestring : "";
        x.synced = true;
        if (!x.id.empty() && x.at > 0 && items->size() < ReminderList::kMax) items->push_back(std::move(x));
    }
    return true;
}

std::string ReminderWhen(int64_t at, int64_t now) {
    std::time_t t = static_cast<std::time_t>(at), n = static_cast<std::time_t>(now);
    std::tm a{}, b{};
    localtime_r(&t, &a);
    localtime_r(&n, &b);
    bool today = a.tm_year == b.tm_year && a.tm_yday == b.tm_yday;
    char when[32];
    std::strftime(when, sizeof when, today ? "%H:%M" : "%d.%m. %H:%M", &a);
    return when;
}

void FormatClock(int64_t unix_s, bool english, std::string* time, std::string* date) {
    static const char* const kDayDe[] = {"Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag"};
    static const char* const kDayEn[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static const char* const kMonDe[] = {"Januar", "Februar", "März", "April", "Mai", "Juni", "Juli",
                                         "August", "September", "Oktober", "November", "Dezember"};
    static const char* const kMonEn[] = {"January", "February", "March", "April", "May", "June", "July",
                                         "August", "September", "October", "November", "December"};
    time_t t = static_cast<time_t>(unix_s);
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[64];
    std::snprintf(buf, sizeof buf, "%02d:%02d", tm.tm_hour, tm.tm_min);
    *time = buf;
    if (english) std::snprintf(buf, sizeof buf, "%s, %s %d", kDayEn[tm.tm_wday], kMonEn[tm.tm_mon], tm.tm_mday);
    else std::snprintf(buf, sizeof buf, "%s, %d. %s", kDayDe[tm.tm_wday], tm.tm_mday, kMonDe[tm.tm_mon]);
    *date = buf;
}

}  // namespace owui
