// SPDX-License-Identifier: MIT
// Bedienoberfläche von OWUI Ink (LVGL 9, Hochformat 684×1216, 16 Graustufen).
// Liest den Zustand aus dem AppController und ruft dessen Aktionen; kennt keine Hardware.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "lvgl.h"
#include "owui/app_controller.h"
#include "owui/device_settings.h"
#include "owui/eink_refresh.h"
#include "owui/firmware_update.h"
#include "owui/hid_keyboard.h"
#include "owui/hub_sync.h"

namespace owui::ui {

enum class Key { Talk, Home, Prev, Next, VolUp, VolDown, Power };

enum class Screen { Conversation, Keyboard, Assistants, Network, Dock, Setup, Chats, Image, Meeting, Settings, Keys, Sleep, PowerMenu, Sources, Reader, Notes, NoteEdit, Library, Workshop, Inbox, Reminders,
                    AudioTest, EdgeKeys };
const char* ScreenName(Screen s);  // z. B. "reader" (Bericht an den Hub, Tests)

// Gerätewerte, die nicht aus OpenWebUI kommen (Uhr, Akku, Funk)
struct DeviceStatus {
    std::string time = "--:--";
    std::string date;
    int battery = -1;          // Prozent, -1 = unbekannt
    bool charging = false;
    bool docked = false;       // USB-Strom (Dock oder Kabel)
    bool power_known = false;  // Akkustrom/-spannung gemessen (nur echtes Gerät)
    int battery_ma = 0;        // Akkustrom, negativ = Entladen
    int battery_mv = 0;
    bool standby = false;      // Bereitschaft der Hardware (Power-Taste), unabhängig vom Standby-Bild
    int wifi_bars = 0;         // 0–4
    int cell_bars = 0;         // 0–4
    bool cellular_present = true;
    std::string ssid;
    std::string operator_name;
    std::string setup_ssid = "OWUI-Ink";
    std::string setup_password;
    std::string setup_note;    // Fortschritt der Einrichtung (leer = warten)
    bool setup_failed = false;
    std::string version;       // Firmware-Version (leer = aus dem Build)
};

// Firmware-Updates übers Netz (nur echtes Gerät). install läuft im Hintergrund und startet bei Erfolg neu;
// sonst meldet es done(false, Grund) in der UI-Schleife.
struct Updater {
    std::string public_key;  // 64 Hex-Zeichen; leer = keine Updates
    size_t max_size = 0;     // Größe der Update-Partition
    std::function<void(const OtaManifest&, std::function<void(bool ok, const std::string& why)> done)> install;
};

class Ui {
public:
    // planner darf nullptr sein (dann bestimmt der Display-Treiber den Refresh selbst)
    Ui(AppController& app, lv_display_t* disp, RefreshPlanner* planner = nullptr);
    ~Ui();

    void Show(Screen s);
    Screen screen() const;
    void SetDeviceStatus(const DeviceStatus& s);
    // Nur Messwerte (Akkustrom/-spannung, Bereitschaft der Hardware) übernehmen, ohne neu zu zeichnen
    void SetPowerReading(const DeviceStatus& s);
    void OnKey(Key k, bool pressed);
    void OnAppChange(uint32_t dirty);  // an AppController::on_change hängen
    void Tick(int64_t now_ms);         // regelmäßig aus der UI-Schleife (bündelt Streaming-Updates)
    void Relayout();                   // nach Sprachwechsel
    // Für den Display-Treiber: wie die gerade gezeichneten Bereiche auf das Panel sollen
    RefreshMode refresh_hint() const;
    // Geräteeinstellungen (Licht, Lautstärke, Schrift, Standby) – für Hub-Anzeige und Tests
    const DeviceSettings& settings() const;
    bool quick_open() const;
    void SetSettings(const DeviceSettings& s);  // z. B. aus dem Hub; speichert und zeichnet neu
    // Abgleich mit dem Hub (Einstellungen, Schnellstart, Bericht mit Zustand, Wörter vergessen): wach alle
    // 5 Minuten und kurz nach dem Aufwachen. Das virtuelle Gerät gleicht selbst in device.js ab.
    void EnableHubSync(bool on);
    ReportStatus report_status() const;  // Zustand für den Bericht an den Hub
    // Updates: fragt den Hub kurz nach dem Start und alle 6 Stunden (GET /api/ota/manifest). Ein gültig
    // signiertes, neueres Update steht unter Einstellungen → Update; am Strom und in Ruhe installiert es sich selbst.
    void SetUpdater(Updater u);
    std::string update_offer() const;  // angebotene Version (leer = keine)

    // Für Simulator und Tests
    int page() const;
    int page_count() const;
    void SetKeyboardText(const std::string& text);
    // Echte Tastatur (Browser, später BLE): nur wirksam, solange die Bildschirmtastatur offen ist
    bool KeyboardInput(const std::string& utf8);
    bool KeyboardBackspace();
    bool KeyboardSubmit();
    // Bluetooth-Tastatur oder Seitenwender (siehe owui/hid_keyboard.h); false = nicht verwendet
    bool OnHid(const HidEvent& ev);
    // Berührung außerhalb des Bildschirms (Rahmentasten, Rohwerte des Touch-Controllers): wird gemessen
    void OnEdgeTouch(int x, int y);
    // Wortvorschläge über der Tastatur (leer, solange Antwortvorschläge stehen)
    const std::vector<std::string>& suggestions() const;
    std::string keyboard_text() const;
    bool ChooseSuggestion(size_t index);
    // Quellen-Seite der letzten Antwort mit Quellen öffnen
    bool OpenSources();
    // Lesemodus für die letzte lange Antwort (oder die mit dieser id)
    bool OpenReader(const std::string& msg_id = {});
    bool ReaderReadAloud();  // „Vorlesen ab hier“

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace owui::ui
