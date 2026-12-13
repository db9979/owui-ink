// SPDX-License-Identifier: MIT
// Arbeit aus anderen Tasks (HTTP, WLAN, Webserver) in die UI-Schleife holen: Der Kern läuft in genau
// einem Thread (siehe owui/platform.h).
#pragma once
#include <cstdint>
#include <functional>

namespace owui::esp {

void MainQueueInit();
// Aus jeder Task: fn läuft später in der UI-Schleife. false, wenn die Warteschlange voll ist.
bool PostToMain(std::function<void()> fn);
// Aus einer anderen Task: fn in der UI-Schleife ausführen und darauf warten (höchstens timeout_ms).
bool RunOnMain(std::function<void()> fn, uint32_t timeout_ms);
// In der UI-Schleife: alles Angestaute ausführen. wait_ms: so lange auf die erste Aufgabe warten.
void DrainMain(uint32_t wait_ms);

}  // namespace owui::esp
