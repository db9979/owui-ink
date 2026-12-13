// SPDX-License-Identifier: MIT
// Anbindung des Metalio E-Ink4 Plus (plus_hal aus dem Herstellerskelett) an LVGL und die Oberfläche:
// Bild → EPDiy (Gray4, natives Querformat), Touch → LVGL, BOOT halten = sprechen, Lautstärke,
// Power-Taste, Akku. Noch offen (siehe docs/hardware.md): Bezel-Tasten HOME/‹/›, Audio über den
// BT-Audio-Chip, Frontlicht-Regler, 4G.
#pragma once
#include <string>

#include "lvgl.h"
#include "owui/eink_refresh.h"
#include "owui_ui/ui.h"

namespace owui::esp {

class PlusBoard {
public:
    static void EarlyWake();  // als Allererstes in app_main (kurzes Antippen weckt nicht aus dem Tiefschlaf)
    bool Init(std::string* error);
    bool ready() const { return ready_; }
    // Display und Touch an LVGL hängen (Puffer im Hochformat 684×1216, L8)
    void Attach(lv_display_t* disp, ui::Ui* ui);
    // Aus der UI-Schleife: Tasten, Lautstärke, Power, Akku, ausstehende Bilder
    void Poll(ui::Ui& ui, ui::DeviceStatus& status, int64_t now_ms);

private:
    bool ready_ = false;
    bool talk_down_ = false;
    int64_t talk_since_ = 0;
    bool talk_raw_ = false;
    int64_t battery_due_ = 0;
};

}  // namespace owui::esp
