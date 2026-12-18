// SPDX-License-Identifier: MIT
// Energieverwaltung am Gerät: Taktsenkung (esp_pm), WLAN-Stromsparen und Light-Sleep je nach Energiezustand der UI.
#pragma once
#include "owui/platform.h"

namespace owui::esp {

// Nach dem Start des WLANs aufrufen: Taktsenkung einrichten, zunächst voller Takt (Active).
void PowerInit();
// Active: voller Takt. Idle: Takt darf sinken. Standby: dazu WLAN sparsamer, Touch seltener abfragen und mit
// deep automatischer Light-Sleep.
void PowerSetMode(PowerMode mode, bool deep);
bool PowerInStandby();

}  // namespace owui::esp
