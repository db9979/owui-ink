// SPDX-License-Identifier: MIT
#include "esp_http.h"

#include <atomic>
#include <cstring>
#include <string>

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
    auto* job = static_cast<EspHttp::Job*>(e->user_data);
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

void Run(std::shared_ptr<EspHttp::Job> job) {
    esp_http_client_config_t cfg = {};
    cfg.url = job->req.url.c_str();
    cfg.timeout_ms = kConnectTimeoutMs;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.buffer_size = 4096;
    cfg.buffer_size_tx = 2048;
    cfg.keep_alive_enable = true;
    cfg.event_handler = OnEvent;
    cfg.user_data = job.get();
    const std::string& m = job->req.method;
    cfg.method = m == "POST" ? HTTP_METHOD_POST : m == "DELETE" ? HTTP_METHOD_DELETE
               : m == "PUT" ? HTTP_METHOD_PUT : HTTP_METHOD_GET;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return Finish(job, HttpError::Io);
    for (auto& [k, v] : job->req.headers) esp_http_client_set_header(c, k.c_str(), v.c_str());

    esp_err_t err = esp_http_client_open(c, static_cast<int>(job->req.body.size()));
    if (err == ESP_OK && !job->req.body.empty()) {
        size_t off = 0;
        while (off < job->req.body.size() && !job->cancelled) {
            int n = esp_http_client_write(c, job->req.body.data() + off, static_cast<int>(job->req.body.size() - off));
            if (n <= 0) { err = ESP_FAIL; break; }
            off += static_cast<size_t>(n);
        }
    }
    if (err == ESP_OK && esp_http_client_fetch_headers(c) < 0) err = ESP_ERR_HTTP_FETCH_HEADER;
    if (err != ESP_OK || job->cancelled) {
        esp_http_client_cleanup(c);
        return Finish(job, err == ESP_OK ? HttpError::Io : MapError(err));
    }
    HttpHead head{esp_http_client_get_status_code(c), job->content_type};
    PostToMain([job, head] { if (!job->cancelled && job->h.on_head) job->h.on_head(head); });

    esp_http_client_set_timeout_ms(c, kReadSliceMs);
    std::string buf(2048, '\0');
    int64_t last = esp_timer_get_time() / 1000;
    HttpError result = HttpError::None;
    while (!job->cancelled) {
        int n = esp_http_client_read(c, buf.data(), static_cast<int>(buf.size()));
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
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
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

void EspHttp::Cancel(uint32_t id) {
    auto it = active_.find(id);
    if (it == active_.end()) return;
    it->second->cancelled = true;
    active_.erase(it);
}

}  // namespace owui::esp
