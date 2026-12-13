// SPDX-License-Identifier: MIT
#include "wifi_net.h"

#include <algorithm>
#include <cstring>
#include <memory>

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "main_queue.h"

namespace owui::esp {
namespace {

const char* TAG = "wifi";

WifiNet* g_self = nullptr;
std::vector<WifiCred> g_nets;
size_t g_try = 0;
int g_fails = 0;
bool g_joining = false;
bool g_up = false;
esp_timer_handle_t g_retry = nullptr;
SetupFlow* g_flow = nullptr;
httpd_handle_t g_httpd = nullptr;

void TryConnect(const WifiCred& w) {
    wifi_config_t wc = {};
    std::strncpy(reinterpret_cast<char*>(wc.sta.ssid), w.ssid.c_str(), sizeof(wc.sta.ssid) - 1);
    std::strncpy(reinterpret_cast<char*>(wc.sta.password), w.pass.c_str(), sizeof(wc.sta.password) - 1);
    wc.sta.threshold.authmode = w.pass.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    wc.sta.pmf_cfg.capable = true;
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    esp_wifi_connect();
}

void RetryLater(int ms) {
    if (!g_retry) {
        esp_timer_create_args_t a = {};
        a.callback = [](void*) {
            if (!g_nets.empty() && !g_up && !g_joining) TryConnect(g_nets[g_try % g_nets.size()]);
        };
        a.name = "wifi_retry";
        esp_timer_create(&a, &g_retry);
    }
    esp_timer_stop(g_retry);
    esp_timer_start_once(g_retry, static_cast<uint64_t>(ms) * 1000);
}

void OnEvent(void*, esp_event_base_t base, int32_t id, void*) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (!g_nets.empty()) TryConnect(g_nets[0]);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        bool was_up = g_up;
        g_up = false;
        if (was_up) PostToMain([] { if (g_self && g_self->on_link) g_self->on_link(false); });
        if (g_joining) {
            if (++g_fails < 3) {
                esp_wifi_connect();
            } else {
                g_joining = false;
                PostToMain([] { if (g_self && g_self->on_join) g_self->on_join(false); });
            }
            return;
        }
        if (g_nets.empty()) return;
        // nächstes bekanntes Netz; nach einer Runde länger warten (Akku)
        ++g_try;
        int round = static_cast<int>(g_try / g_nets.size());
        RetryLater(round == 0 ? 500 : std::min(60000, 2000 * round));
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        g_up = true;
        g_try = 0;
        g_fails = 0;
        bool joined = g_joining;
        g_joining = false;
        PostToMain([joined] {
            if (!g_self) return;
            if (g_self->on_link) g_self->on_link(true);
            if (joined && g_self->on_join) g_self->on_join(true);
        });
    }
}

// ------------------------------------------------------------ Einrichtungsseite

const char* StatusLine(int s) {
    switch (s) {
        case 200: return "200 OK";
        case 202: return "202 Accepted";
        case 302: return "302 Found";
        case 400: return "400 Bad Request";
        case 409: return "409 Conflict";
        default: return "404 Not Found";
    }
}

esp_err_t Serve(httpd_req_t* req) {
    std::string body;
    if (req->method == HTTP_POST) {
        size_t len = std::min<size_t>(req->content_len, 4096);
        body.resize(len);
        size_t got = 0;
        while (got < len) {
            int n = httpd_req_recv(req, body.data() + got, len - got);
            if (n <= 0) return ESP_FAIL;
            got += static_cast<size_t>(n);
        }
    }
    std::string path = req->uri;
    if (path.rfind("/scan", 0) == 0 && g_self) {
        auto nets = g_self->Scan();  // blockiert kurz in der Webserver-Task, nicht in der UI
        RunOnMain([nets] { if (g_flow) g_flow->SetScanResults(nets); }, 2000);
    }
    auto res = std::make_shared<SetupFlow::Response>();
    std::string method = req->method == HTTP_POST ? "POST" : "GET";
    bool done = RunOnMain([res, method, path, body] {
        if (g_flow) *res = g_flow->Handle(method, path, body);
    }, 5000);
    if (!done) res->status = 404;
    httpd_resp_set_status(req, StatusLine(res->status));
    httpd_resp_set_type(req, res->content_type.c_str());
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (!res->location.empty()) httpd_resp_set_hdr(req, "Location", res->location.c_str());
    return httpd_resp_send(req, res->body.data(), static_cast<ssize_t>(res->body.size()));
}

// Alle DNS-Anfragen mit 192.168.4.1 beantworten: Handys öffnen so die Einrichtungsseite von selbst.
void DnsTask(void*) {
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(53);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (sock < 0 || bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
        ESP_LOGW(TAG, "DNS für die Einrichtung nicht gestartet");
        if (sock >= 0) close(sock);
        vTaskDelete(nullptr);
        return;
    }
    uint8_t buf[512];
    for (;;) {
        sockaddr_in from = {};
        socklen_t fl = sizeof from;
        int n = recvfrom(sock, buf, sizeof buf - 16, 0, reinterpret_cast<sockaddr*>(&from), &fl);
        if (n < 12) continue;
        // Frage überspringen (QNAME, QTYPE, QCLASS)
        int p = 12;
        while (p < n && buf[p] != 0) p += buf[p] + 1;
        p += 5;
        if (p > n) continue;
        uint16_t qtype = static_cast<uint16_t>(buf[p - 4] << 8 | buf[p - 3]);
        buf[2] = 0x81;
        buf[3] = 0x80;  // Antwort, rekursiv verfügbar, kein Fehler
        buf[6] = 0;
        buf[7] = qtype == 1 ? 1 : 0;  // eine Antwort nur für A
        buf[8] = buf[9] = buf[10] = buf[11] = 0;
        int out = p;
        if (qtype == 1) {
            const uint8_t ans[] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 168, 4, 1};
            std::memcpy(buf + out, ans, sizeof ans);
            out += sizeof ans;
        }
        sendto(sock, buf, out, 0, reinterpret_cast<sockaddr*>(&from), fl);
    }
}

}  // namespace

bool WifiNet::Init() {
    g_self = this;
    if (esp_netif_init() != ESP_OK) return false;
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&cfg) != ESP_OK) return false;
    esp_wifi_set_storage(WIFI_STORAGE_RAM);  // Netze speichert OWUI Ink selbst
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, OnEvent, nullptr);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, OnEvent, nullptr);
    esp_wifi_set_mode(WIFI_MODE_STA);
    if (esp_wifi_start() != ESP_OK) return false;
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    return true;
}

void WifiNet::Connect(std::vector<WifiCred> nets) {
    g_nets = std::move(nets);
    g_try = 0;
    if (!g_nets.empty()) TryConnect(g_nets[0]);
}

void WifiNet::Join(const std::string& ssid, const std::string& pass) {
    g_joining = true;
    g_fails = 0;
    esp_wifi_disconnect();
    TryConnect({ssid, pass});
}

bool WifiNet::StartSetup(const std::string& ssid, const std::string& pass, SetupFlow* flow) {
    g_flow = flow;
    esp_netif_create_default_wifi_ap();
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    wifi_config_t ap = {};
    std::strncpy(reinterpret_cast<char*>(ap.ap.ssid), ssid.c_str(), sizeof(ap.ap.ssid) - 1);
    ap.ap.ssid_len = static_cast<uint8_t>(std::min<size_t>(ssid.size(), sizeof(ap.ap.ssid)));
    std::strncpy(reinterpret_cast<char*>(ap.ap.password), pass.c_str(), sizeof(ap.ap.password) - 1);
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap.ap.max_connection = 2;
    ap.ap.channel = 1;
    if (esp_wifi_set_config(WIFI_IF_AP, &ap) != ESP_OK) return false;

    httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
    hc.uri_match_fn = httpd_uri_match_wildcard;
    hc.stack_size = 8192;
    hc.lru_purge_enable = true;
    if (httpd_start(&g_httpd, &hc) != ESP_OK) return false;
    for (httpd_method_t m : {HTTP_GET, HTTP_POST}) {
        httpd_uri_t u = {};
        u.uri = "/*";
        u.method = m;
        u.handler = Serve;
        httpd_register_uri_handler(g_httpd, &u);
    }
    xTaskCreate(DnsTask, "setup_dns", 3072, nullptr, 4, nullptr);
    ESP_LOGI(TAG, "Einrichtung: WLAN %s, http://192.168.4.1/", ssid.c_str());
    return true;
}

std::vector<std::string> WifiNet::Scan() {
    std::vector<std::string> out;
    if (esp_wifi_scan_start(nullptr, true) != ESP_OK) return out;
    uint16_t n = 20;
    wifi_ap_record_t recs[20];
    if (esp_wifi_scan_get_ap_records(&n, recs) != ESP_OK) return out;
    std::sort(recs, recs + n, [](const wifi_ap_record_t& a, const wifi_ap_record_t& b) { return a.rssi > b.rssi; });
    for (uint16_t i = 0; i < n; ++i) out.emplace_back(reinterpret_cast<const char*>(recs[i].ssid));
    return out;
}

std::string WifiNet::MacSuffix() const {
    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char buf[8];
    std::snprintf(buf, sizeof buf, "%02X%02X", mac[4], mac[5]);
    return buf;
}

int WifiNet::Bars() const {
    wifi_ap_record_t ap = {};
    if (!g_up || esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return 0;
    return ap.rssi > -55 ? 4 : ap.rssi > -65 ? 3 : ap.rssi > -75 ? 2 : 1;
}

std::string WifiNet::Ssid() const {
    wifi_ap_record_t ap = {};
    if (!g_up || esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return {};
    return reinterpret_cast<const char*>(ap.ssid);
}

}  // namespace owui::esp
