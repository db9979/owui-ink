// SPDX-License-Identifier: MIT
// Mikrofon und Lautsprecher über den BT-Audio-Chip des Metalio E-Ink4 Plus (ESP = I2S-Slave).
#pragma once
#include <cstdint>

namespace bt_audio {

struct Config {
    int uart_port = 1;
    int uart_tx = 39, uart_rx = 38;
    int bclk = 42, ws = 43, dout = 44, din = 45;
    int sample_rate = 16000;
    bool (*set_pa)(bool on) = nullptr;  // Verstärker (darf nicht in dieses Modul zurückrufen)
};

enum class State { Off, Starting, Ready, Failed };

// Startet im Hintergrund: UART, Modus 1 per AT (3 Wiederholungen), dann I2S. Kehrt sofort zurück.
void Start(const Config& cfg);
State GetState();
// Wartet höchstens timeout_ms auf Ready (nur aus Hintergrund-Tasks rufen).
bool WaitReady(int timeout_ms);

// Lautsprecher: mono 16 kHz, Lautstärke 0–100 (quadratisch). Blockiert, bis der DMA die Daten genommen hat.
int Write(const int16_t* mono, int samples, int volume);
// Mikrofon: liest bis zu `frames` Abtastwerte (mono, 16 kHz). Blockiert höchstens ~250 ms. 0 = nichts/Fehler.
int ReadMic(int16_t* mono, int frames);
void SetPa(bool on);

}  // namespace bt_audio
