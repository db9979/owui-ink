// SPDX-License-Identifier: MIT
// owui::FileStore auf SPIFFS (Partition "assets", eingehängt unter /cache): Offline-Speicher für Bücher,
// Chats und Listen. Schreiben läuft in einer eigenen Task mit niedriger Priorität, damit die Oberfläche
// nicht auf den Flash wartet; Lesen sieht noch nicht geschriebene Daten sofort.
#pragma once
#include <map>
#include <optional>
#include <string>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "owui/platform.h"

namespace owui::esp {

class SpiffsFileStore : public FileStore {
public:
    bool Init();  // einhängen; lässt es sich nicht lesen, wird formatiert (Inhalt ist nur Cache)
    bool Read(std::string_view name, std::string& out) const override;
    bool Write(std::string_view name, std::string_view data) override;
    void Remove(std::string_view name) override;
    std::vector<FileInfo> List() const override;
    size_t Capacity() const override { return capacity_; }

private:
    struct Pending {
        std::optional<std::string> data;  // leer = löschen
        uint32_t gen = 0;
    };
    size_t capacity_ = 0;
    bool ready_ = false;
    mutable SemaphoreHandle_t mu_ = nullptr;
    SemaphoreHandle_t wake_ = nullptr;
    std::map<std::string, Pending, std::less<>> pending_;
    uint32_t gen_ = 0;
    static void TaskMain(void* self);
    void Run();
    static std::string Path(std::string_view name);
};

}  // namespace owui::esp
