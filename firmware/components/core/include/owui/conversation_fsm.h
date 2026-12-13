// SPDX-License-Identifier: MIT
// Zustandsautomat eines Gesprächs-Durchlaufs (Sprache oder Text).
// Rein logisch und host-testbar; Audio/Netz/UI reagieren auf Zustandswechsel.
#pragma once
#include <functional>

namespace owui {

enum class ConvState {
    Idle,          // bereit
    Listening,     // Sprechtaste gehalten, Audio wird gestreamt
    Transcribing,  // Taste losgelassen, warte auf STT
    Thinking,      // Frage gesendet, warte auf erstes Token
    Answering,     // Tokens kommen (und/oder TTS spielt)
    Error,
};

enum class ConvEvent {
    PttDown,         // Sprechtaste gedrückt / Hands-free gestartet
    PttUp,           // losgelassen bzw. VAD-Ende
    TextSubmitted,   // Tastatur: Senden
    TranscriptReady,
    TranscriptEmpty, // nichts verstanden
    FirstToken,
    StreamDone,      // LLM fertig
    SpeechDone,      // TTS-Warteschlange leer
    Cancel,          // HOME / Abbruch
    Failure,         // Netz-/API-Fehler
};

const char* ToString(ConvState s);

class ConversationFsm {
public:
    using Listener = std::function<void(ConvState from, ConvState to, ConvEvent ev)>;
    explicit ConversationFsm(Listener l = nullptr) : listener_(std::move(l)) {}

    // Gibt true zurück, wenn das Ereignis einen Übergang ausgelöst hat.
    bool Handle(ConvEvent ev);
    ConvState state() const { return state_; }
    // true, solange Sprachausgabe läuft oder aussteht (für Barge-in-Entscheidung).
    bool speaking() const { return speech_pending_; }
    void set_speech_enabled(bool on) { speech_enabled_ = on; }

private:
    void Go(ConvState to, ConvEvent ev);
    ConvState state_ = ConvState::Idle;
    bool stream_done_ = false;
    bool speech_pending_ = false;
    bool speech_enabled_ = true;
    Listener listener_;
};

}  // namespace owui
