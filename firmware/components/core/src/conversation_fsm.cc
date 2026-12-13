// SPDX-License-Identifier: MIT
#include "owui/conversation_fsm.h"

namespace owui {

const char* ToString(ConvState s) {
    switch (s) {
        case ConvState::Idle: return "Idle";
        case ConvState::Listening: return "Listening";
        case ConvState::Transcribing: return "Transcribing";
        case ConvState::Thinking: return "Thinking";
        case ConvState::Answering: return "Answering";
        case ConvState::Error: return "Error";
    }
    return "?";
}

void ConversationFsm::Go(ConvState to, ConvEvent ev) {
    ConvState from = state_;
    state_ = to;
    if (listener_) listener_(from, to, ev);
}

bool ConversationFsm::Handle(ConvEvent ev) {
    // Barge-in und Neustart: Sprechtaste unterbricht jeden Zustand außer Listening.
    if (ev == ConvEvent::PttDown) {
        if (state_ == ConvState::Listening) return false;
        speech_pending_ = false;
        stream_done_ = false;
        Go(ConvState::Listening, ev);
        return true;
    }
    if (ev == ConvEvent::Cancel) {
        if (state_ == ConvState::Idle) return false;
        speech_pending_ = false;
        Go(ConvState::Idle, ev);
        return true;
    }
    if (ev == ConvEvent::Failure) {
        if (state_ == ConvState::Idle) return false;
        speech_pending_ = false;
        Go(ConvState::Error, ev);
        return true;
    }
    switch (state_) {
        case ConvState::Idle:
        case ConvState::Error:
            if (ev == ConvEvent::TextSubmitted) {
                stream_done_ = false;
                Go(ConvState::Thinking, ev);
                return true;
            }
            return false;
        case ConvState::Listening:
            if (ev == ConvEvent::PttUp) { Go(ConvState::Transcribing, ev); return true; }
            return false;
        case ConvState::Transcribing:
            if (ev == ConvEvent::TranscriptReady) { Go(ConvState::Thinking, ev); return true; }
            if (ev == ConvEvent::TranscriptEmpty) { Go(ConvState::Idle, ev); return true; }
            return false;
        case ConvState::Thinking:
            if (ev == ConvEvent::FirstToken) {
                speech_pending_ = speech_enabled_;
                Go(ConvState::Answering, ev);
                return true;
            }
            if (ev == ConvEvent::StreamDone) { Go(ConvState::Idle, ev); return true; }  // leere Antwort
            return false;
        case ConvState::Answering:
            if (ev == ConvEvent::StreamDone) {
                stream_done_ = true;
                if (!speech_pending_) { Go(ConvState::Idle, ev); return true; }
                return false;
            }
            if (ev == ConvEvent::SpeechDone) {
                speech_pending_ = false;
                if (stream_done_) { Go(ConvState::Idle, ev); return true; }
                return false;
            }
            return false;
    }
    return false;
}

}  // namespace owui
