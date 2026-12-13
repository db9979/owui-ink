#include <vector>
#include "check.h"
#include "owui/conversation_fsm.h"
using namespace owui;
using S = ConvState;
using E = ConvEvent;

int main() {
    std::vector<S> seen;
    ConversationFsm f([&](S, S to, E) { seen.push_back(to); });

    // Sprachdurchlauf mit TTS: Ende erst, wenn Stream UND Sprache fertig sind
    CHECK(f.Handle(E::PttDown));
    CHECK(f.Handle(E::PttUp));
    CHECK(f.Handle(E::TranscriptReady));
    CHECK(f.Handle(E::FirstToken));
    CHECK(f.speaking());
    CHECK(!f.Handle(E::StreamDone));
    CHECK(f.state() == S::Answering);
    CHECK(f.Handle(E::SpeechDone));
    CHECK(f.state() == S::Idle);
    CHECK_EQ(seen.size(), size_t(5));

    // Reihenfolge umgekehrt: Sprache vor Stream fertig
    f.Handle(E::PttDown); f.Handle(E::PttUp); f.Handle(E::TranscriptReady); f.Handle(E::FirstToken);
    CHECK(!f.Handle(E::SpeechDone));
    CHECK(f.Handle(E::StreamDone));
    CHECK(f.state() == S::Idle);

    // Barge-in während der Antwort startet sofort eine neue Aufnahme
    f.Handle(E::TextSubmitted); f.Handle(E::FirstToken);
    CHECK(f.Handle(E::PttDown));
    CHECK(f.state() == S::Listening);
    CHECK(!f.speaking());
    CHECK(!f.Handle(E::PttDown));  // erneutes Drücken ändert nichts

    // Nichts verstanden -> zurück zu Idle
    f.Handle(E::PttUp);
    CHECK(f.Handle(E::TranscriptEmpty));
    CHECK(f.state() == S::Idle);

    // Fehler und Abbruch
    f.Handle(E::TextSubmitted);
    CHECK(f.Handle(E::Failure));
    CHECK(f.state() == S::Error);
    CHECK(f.Handle(E::TextSubmitted));  // aus dem Fehler heraus erneut senden
    CHECK(f.Handle(E::Cancel));
    CHECK(f.state() == S::Idle);
    CHECK(!f.Handle(E::Cancel));

    // Ohne Sprachausgabe endet die Antwort mit dem Stream
    f.set_speech_enabled(false);
    f.Handle(E::TextSubmitted); f.Handle(E::FirstToken);
    CHECK(f.Handle(E::StreamDone));
    CHECK(f.state() == S::Idle);

    // Unpassende Ereignisse werden ignoriert
    CHECK(!f.Handle(E::PttUp));
    CHECK(!f.Handle(E::FirstToken));

    TEST_MAIN_END();
}
