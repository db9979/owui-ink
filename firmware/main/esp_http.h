// SPDX-License-Identifier: MIT
// owui::Http über esp_http_client: jede Anfrage in einer eigenen Task, Verbindungen werden wiederverwendet; Antworten kommen über die
// Main-Queue in der UI-Schleife an. Datenstücke werden sofort weitergereicht (SSE/Streaming).
#pragma once
#include <map>
#include <string>
#include <memory>

#include "owui/platform.h"

namespace owui::esp {

class EspHttp : public Http {
public:
    uint32_t Send(HttpRequest req, HttpHandlers h) override;
    void Cancel(uint32_t id) override;
    void Warm(const std::string& url) override;
    void Stats(int* reused, int* fresh) const;  // Anfragen über bestehende bzw. neue Verbindung
    struct Job;

private:
    uint32_t next_ = 0;
    std::map<uint32_t, std::shared_ptr<Job>> active_;
    std::map<std::string, int64_t> warming_;  // Host → letzter Vorab-Aufbau
};

}  // namespace owui::esp
