idf_component_register(SRCS "app_main.cc" "ota_esp.cc" "main_queue.cc" "nvs_storage.cc" "esp_http.cc" "wifi_net.cc" "board_plus.cc"
                       INCLUDE_DIRS "."
                       REQUIRES core ui esp_timer app_update esp_http_client esp_partition esp_app_format mbedtls
                                nvs_flash esp_wifi esp_netif esp_event esp_http_server lwip
                                plus_hal esp_driver_gpio)

# Öffentlicher Schlüssel für signierte Updates (leer = Updates aus), siehe docs/updates.md
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/../ota_signing_key.pub" OWUI_OTA_KEY_LINES REGEX "^[0-9a-fA-F]+$")
set(OWUI_OTA_KEY "")
foreach(line ${OWUI_OTA_KEY_LINES})
    string(LENGTH "${line}" len)
    if(len EQUAL 64)
        set(OWUI_OTA_KEY "${line}")
    endif()
endforeach()
target_compile_definitions(${COMPONENT_LIB} PRIVATE OWUI_OTA_PUBLIC_KEY="${OWUI_OTA_KEY}")
