// SPDX-License-Identifier: MIT
// Einstiegspunkt. Phase 0: startet nur den portablen Kern und protokolliert;
// Board-HAL, UI, Audio und Netz folgen in Phase 1/2 (siehe docs/konzept.md).
#include "esp_log.h"
#include "owui/conversation_fsm.h"
#include "owui/i18n.h"

static const char* TAG = "owui-ink";

extern "C" void app_main(void) {
    owui::SetUiLang(owui::UiLang::De);
    owui::ConversationFsm fsm([](owui::ConvState from, owui::ConvState to, owui::ConvEvent) {
        ESP_LOGI(TAG, "Zustand %s -> %s", owui::ToString(from), owui::ToString(to));
    });
    ESP_LOGI(TAG, "OWUI Ink startet – %s", owui::Tr(owui::StrId::HoldToTalk));
    fsm.Handle(owui::ConvEvent::TextSubmitted);
    fsm.Handle(owui::ConvEvent::Cancel);
}
