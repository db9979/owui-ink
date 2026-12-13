// SPDX-License-Identifier: MIT
#include "esp_http.h"

#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "main_queue.h"

namespace owui::esp {

struct EspHttp::Job {
    uint32_t id = 0;
    HttpRequest req;
    HttpHandlers h;
    std::atomic<bool> cancelled{false};
    std::string content_type;
};

namespace {

const char* TAG = "http";
constexpr int kConnectTimeoutMs = 15000;
constexpr int kReadSliceMs = 150;        // kurze Lesefenster: Tokens sofort weitergeben
constexpr int64_t kIdleLimitMs = 180000;  // so lange darf ein Stream schweigen (Modelle denken lange)

esp_err_t OnEvent(esp_http_client_event_t* e) {
    auto* job = static_cast<EspHttp::Job*>(e->user_data);  // nullptr, solange das Handle im Vorrat liegt
    if (e->event_id == HTTP_EVENT_ON_HEADER && job && strcasecmp(e->header_key, "Content-Type") == 0)
        job->content_type = e->header_value;
    return ESP_OK;
}

HttpError MapError(esp_err_t err) {
    if (err == ESP_ERR_HTTP_CONNECT) return HttpError::Connect;
    if (err == ESP_ERR_HTTP_EAGAIN || err == ESP_ERR_TIMEOUT) return HttpError::Timeout;
    if (err >= 0x8000 && err < 0x9000) return HttpError::Tls;  // ESP_ERR_ESP_TLS_* / mbedTLS
    return HttpError::Io;
}

void Finish(const std::shared_ptr<EspHttp::Job>& job, HttpError err) {
    PostToMain([job, err] {
        if (!job->cancelled && job->h.on_done) job->h.on_done(err);
        job->cancelled = true;  // genau einmal
    });
}

// ---------------------------------------------------------------- Verbindungen wiederverwenden
// Jede neue HTTPS-Verbindung kostet auf dem ESP32 einen TLS-Handshake (einige hundert Millisekunden,
// über 4G mehr). Deshalb bleiben Client-Handles nach einer Anfrage im Vorrat: Ist die Verbindung noch
// offen (Keep-Alive), geht die nächste Anfrage an denselben Host ohne neuen Aufbau. Ist sie zu, hat
// das Handle noch das TLS-Session-Ticket und der neue Aufbau ist deutlich kürzer.

struct Pooled {
    std::string host;                  // scheme://host:port
    esp_http_client_handle_t c = nullptr;
    std::vector<std::string> headers;  // gesetzte eigene Header, vor der nächsten Anfrage löschen
    int64_t idle_since = 0;
};

constexpr size_t kPoolMax = 4;            // so viele Handles warten höchstens (je TLS-Puffer im PSRAM)
constexpr int64_t kPoolIdleMs = 55000;    // länger hält kaum ein Server/Proxy eine leere Verbindung

std::mutex g_pool_mu;
std::vector<Pooled> g_pool;
std::atomic<int> g_reused{0}, g_fresh{0};

std::string HostKey(const std::string& url) {
    size_t scheme_end = url.find("://");
    if (scheme_end == std::string::npos) return url;
    size_t path = url.find('/', scheme_end + 3);
    return url.substr(0, path);
}

bool TakePooled(const std::string& host, Pooled* out) {
    std::lock_guard<std::mutex> lock(g_pool_mu);
    int64_t now = esp_timer_get_time() / 1000;
    for (auto it = g_pool.begin(); it != g_pool.end(); ++it) {
        if (it->host != host) continue;
        *out = std::move(*it);
        g_pool.erase(it);
        if (now - out->idle_since > kPoolIdleMs) esp_http_client_close(out->c);  // vermutlich schon zu
        return true;
    }
    return false;
}

void GivePooled(Pooled p) {
    esp_http_client_handle_t drop = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_pool_mu);
        p.idle_since = esp_timer_get_time() / 1000;
        if (g_pool.size() >= kPoolMax) {  // ältestes Handle verwerfen
            auto oldest = g_pool.begin();
            for (auto it = g_pool.begin(); it != g_pool.end(); ++it)
                if (it->idle_since < oldest->idle_since) oldest = it;
            drop = oldest->c;
            g_pool.erase(oldest);
        }
        g_pool.push_back(std::move(p));
    }
    if (drop) esp_http_client_cleanup(drop);
}

bool HasPooled(const std::string& host) {
    std::lock_guard<std::mutex> lock(g_pool_mu);
    for (auto& p : g_pool) if (p.host == host) return true;
    return false;
}

esp_http_client_method_t Method(const std::string& m) {
    return m == "POST" ? HTTP_METHOD_POST : m == "DELETE" ? HTTP_METHOD_DELETE
         : m == "PUT" ? HTTP_METHOD_PUT : m == "HEAD" ? HTTP_METHOD_HEAD : HTTP_METHOD_GET;
}

// Handle für die Anfrage: aus dem Vorrat (reused = true) oder neu
bool Acquire(EspHttp::Job& job, Pooled* p, bool* reused) {
    std::string host = HostKey(job.req.url);
    *reused = TakePooled(host, p);
    if (*reused) {
        for (auto& k : p->headers) esp_http_client_delete_header(p->c, k.c_str());
        p->headers.clear();
        esp_http_client_set_url(p->c, job.req.url.c_str());
        esp_http_client_set_method(p->c, Method(job.req.method));
        esp_http_client_set_timeout_ms(p->c, kConnectTimeoutMs);
        esp_http_client_set_user_data(p->c, &job);
    } else {
        esp_http_client_config_t cfg = {};
        cfg.url = job.req.url.c_str();
        cfg.timeout_ms = kConnectTimeoutMs;
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        cfg.buffer_size = 4096;
        cfg.buffer_size_tx = 2048;
        cfg.keep_alive_enable = true;  // TCP-Keepalive: tote Verbindungen schneller erkennen
#if CONFIG_ESP_TLS_CLIENT_SESSION_TICKETS
        cfg.save_client_session = true;  // Session-Ticket: Wiederaufbau ohne vollen Handshake
#endif
        cfg.event_handler = OnEvent;
        cfg.user_data = &job;
        cfg.method = Method(job.req.method);
        p->host = host;
        p->c = esp_http_client_init(&cfg);
        if (!p->c) return false;
    }
    for (auto& [k, v] : job.req.headers) {
        esp_http_client_set_header(p->c, k.c_str(), v.c_str());
        p->headers.push_back(k);
    }
    return true;
}

// Anfrage senden und Kopf lesen; ESP_OK oder Fehler
esp_err_t SendAndHead(EspHttp::Job& job, esp_http_client_handle_t c) {
    esp_err_t err = esp_http_client_open(c, static_cast<int>(job.req.body.size()));
    if (err == ESP_OK && !job.req.body.empty()) {
        size_t off = 0;
        while (off < job.req.body.size() && !job.cancelled) {
            int n = esp_http_client_write(c, job.req.body.data() + off, static_cast<int>(job.req.body.size() - off));
            if (n <= 0) { err = ESP_FAIL; break; }
            off += static_cast<size_t>(n);
        }
    }
    if (err == ESP_OK && esp_http_client_fetch_headers(c) < 0) err = ESP_ERR_HTTP_FETCH_HEADER;
    if (err == ESP_OK && esp_http_client_get_status_code(c) <= 0) err = ESP_ERR_HTTP_FETCH_HEADER;
    return err;
}

void Run(std::shared_ptr<EspHttp::Job> job) {
    Pooled p;
    bool reused = false;
    if (!Acquire(*job, &p, &reused)) return Finish(job, HttpError::Io);
    esp_err_t err = SendAndHead(*job, p.c);
    if (err != ESP_OK && reused && !job->cancelled) {
        // Server hat die wartende Verbindung inzwischen geschlossen: einmal frisch versuchen
        esp_http_client_close(p.c);
        job->content_type.clear();
        err = SendAndHead(*job, p.c);
        reused = false;
    }
    (reused ? g_reused : g_fresh)++;
    if (err != ESP_OK || job->cancelled) {
        esp_http_client_close(p.c);
        GivePooled(std::move(p));  // Handle behält das Session-Ticket
        return Finish(job, err == ESP_OK ? HttpError::Io : MapError(err));
    }
    HttpHead head{esp_http_client_get_status_code(p.c), job->content_type};
    PostToMain([job, head] { if (!job->cancelled && job->h.on_head) job->h.on_head(head); });

    esp_http_client_set_timeout_ms(p.c, kReadSliceMs);
    std::string buf(2048, '\0');
    int64_t last = esp_timer_get_time() / 1000;
    HttpError result = HttpError::None;
    while (!job->cancelled) {
        int n = esp_http_client_read(p.c, buf.data(), static_cast<int>(buf.size()));
        int64_t now = esp_timer_get_time() / 1000;
        if (n > 0) {
            last = now;
            std::string chunk(buf.data(), static_cast<size_t>(n));
            PostToMain([job, chunk = std::move(chunk)] { if (!job->cancelled && job->h.on_data) job->h.on_data(chunk); });
            continue;
        }
        if (n == -ESP_ERR_HTTP_EAGAIN) {
            if (now - last > kIdleLimitMs) { result = HttpError::Timeout; break; }
            continue;
        }
        if (n < 0) result = HttpError::Io;
        break;  // 0 = Antwort vollständig
    }
    // Verbindung offen lassen nur, wenn die Antwort ganz gelesen ist und der Server Keep-Alive will
    bool keep = result == HttpError::None && !job->cancelled && esp_http_client_is_complete_data_received(p.c) &&
                esp_http_client_is_persistent_connection(p.c);
    if (!keep) esp_http_client_close(p.c);
    esp_http_client_set_user_data(p.c, nullptr);
    GivePooled(std::move(p));
    Finish(job, result);
}

void Task(void* arg) {
    auto* holder = static_cast<std::shared_ptr<EspHttp::Job>*>(arg);
    Run(*holder);
    delete holder;
    vTaskDelete(nullptr);
}

}  // namespace

uint32_t EspHttp::Send(HttpRequest req, HttpHandlers h) {
    uint32_t id = ++next_;
    if (id == 0) id = ++next_;
    auto job = std::make_shared<Job>();
    job->id = id;
    job->req = std::move(req);
    job->h = std::move(h);
    // Erledigte Anfragen aufräumen (Job lebt über shared_ptr in Task und Queue weiter)
    for (auto it = active_.begin(); it != active_.end();) it = it->second->cancelled ? active_.erase(it) : std::next(it);
    active_[id] = job;
    auto* holder = new std::shared_ptr<Job>(job);
    if (xTaskCreate(Task, "owui_http", 8192, holder, 5, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "Keine Task für %s", job->req.url.c_str());
        delete holder;
        Finish(job, HttpError::Io);
    }
    return id;
}

void EspHttp::Warm(const std::string& url) {
    // Verbindung vorab aufbauen (z. B. beim Drücken der Sprechtaste), damit die eigentliche Anfrage
    // sofort losgeht. Nur, wenn für diesen Host nichts im Vorrat liegt.
    std::string host = HostKey(url);
    int64_t now = esp_timer_get_time() / 1000;
    if (HasPooled(host)) return;
    if (auto it = warming_.find(host); it != warming_.end() && now - it->second < 10000) return;
    warming_[host] = now;
    HttpRequest req;
    req.method = "GET";
    req.url = url;
    Send(std::move(req), {});
}

void EspHttp::Stats(int* reused, int* fresh) const {
    *reused = g_reused;
    *fresh = g_fresh;
}

void EspHttp::Cancel(uint32_t id) {
    auto it = active_.find(id);
    if (it == active_.end()) return;
    it->second->cancelled = true;
    active_.erase(it);
}

}  // namespace owui::esp
