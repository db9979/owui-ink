// SPDX-License-Identifier: MIT
// Oberflächentexte Deutsch/Englisch. Neue Texte: Eintrag in StrId UND in beiden Tabellen
// (i18n.cc); ein Host-Test prüft, dass keine Übersetzung fehlt.
#pragma once
#include <cstddef>

namespace owui {

enum class UiLang { De, En };

enum class StrId : unsigned {
    HoldToTalk,
    ReleaseToSend,
    Listening,
    Transcribing,
    Thinking,
    Speaking,
    Stop,
    You,
    Assistant,
    NewChat,
    ChooseAssistant,
    Send,
    TapForFullscreen,
    NoNetwork,
    InstanceUnreachable,
    InvalidApiKey,
    SttMissing,
    TtsMissing,
    Docked,
    TapAndSpeak,
    NetworkAuto,
    WifiOnly,
    CellularOnly,
    DataSaver,
    SetupScanQr,
    NotOpenWebUi,
    RequestFailed,
    NothingUnderstood,
    Interrupted,
    Sources,
    Suggestions,
    TypeMessage,
    Keyboard,
    Microphone,
    Settings,
    Network,
    DataUsedThisMonth,
    Retry,
    Assistants,
    Models,
    Close,
    SetupStep1,
    SetupStep2,
    SetupStep3,
    WifiNetwork,
    Password,
    Connected,
    Standby,
    NotConnected,
    Charging,
    LastAnswer,
    Cancel,
    Space,
    Cellular,
    Connection,
    HintInvalidKey,
    HintUnreachable,
    HintNotOpenWebUi,
    HintAudioSetup,
    HintNoNetwork,
    Chats,
    NewChatLong,
    Loading,
    NoChats,
    LoadMore,
    Today,
    Yesterday,
    News,
    NewsPrompt,
    ToolRunning,
    QuickActions,
    QuickWeather,
    QuickWeatherPrompt,
    QuickTranslate,
    QuickTranslatePrompt,
    QuickExplain,
    QuickExplainPrompt,
    WebSearchShort,
    EditFirst,
    ToolNamed,
    ImageWord,
    ImageLoading,
    ImageTapToLoad,
    ImageUnsupported,
    ImageTooLarge,
    ImageFailed,
    TapToClose,
    Count  // muss letzter Eintrag bleiben
};

void SetUiLang(UiLang lang);
UiLang GetUiLang();
const char* Tr(StrId id);
const char* Tr(StrId id, UiLang lang);
// "de"/"de-DE" -> De, sonst En
UiLang ParseUiLang(const char* code);

}  // namespace owui
