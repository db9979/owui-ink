idf_component_register(SRCS "app_main.cc" "ota_esp.cc" "main_queue.cc" "nvs_storage.cc" "esp_http.cc" "wifi_net.cc" "board_plus.cc" "file_store_esp.cc" "audio_esp.cc" "power_esp.cc"
                       INCLUDE_DIRS "."
                       REQUIRES core ui esp_timer app_update esp_http_client esp_partition esp_app_format mbedtls
                                nvs_flash esp_wifi esp_netif esp_event esp_http_server lwip
                                plus_hal esp_pm esp_driver_gpio spiffs bt_audio minimp3)

# Öffentlicher Schlüssel für signierte Updates (leer = Updates aus), siehe docs/updates.md
# Datei als Text lesen (file(STRINGS) war im ESP-IDF-Bau unzuverlässig), Zeile mit genau 64 Hex-Zeichen suchen
file(READ "${CMAKE_CURRENT_LIST_DIR}/../ota_signing_key.pub" OWUI_OTA_KEY_FILE)
set(OWUI_OTA_KEY "")
if(OWUI_OTA_KEY_FILE MATCHES "(^|\n)[ \t]*([0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]+)[ \t\r]*(\n|$)")
    string(LENGTH "${CMAKE_MATCH_2}" OWUI_OTA_KEY_LEN)
    if(OWUI_OTA_KEY_LEN EQUAL 64)
        string(TOLOWER "${CMAKE_MATCH_2}" OWUI_OTA_KEY)
    endif()
endif()
if(OWUI_OTA_KEY)
    message(STATUS "OTA-Schlüssel eingebaut: ${OWUI_OTA_KEY}")
else()
    message(STATUS "OTA-Schlüssel: keiner – Updates aus dem Netz sind aus")
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE OWUI_OTA_PUBLIC_KEY="${OWUI_OTA_KEY}")
