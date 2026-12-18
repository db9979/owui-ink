# plus_hal: Hardware-Schicht des Metalio E-Ink4 Plus aus dem offiziellen App-Skelett des Herstellers
# (MIT, siehe LICENSE und PROVENANCE.upstream.json). Anpassungen für OWUI Ink: Bilder für
# Bereitschaft/Aus aus tools/posters/make_posters.py liegen in dieser Komponente.
idf_component_register(
    SRCS "plus_hal.cc" "power/power_i2c.c" "power/cx25601n.cc" "power/bq27220_gauge.cc"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "power" "generated"
    REQUIRES epdiy
    PRIV_REQUIRES esp_driver_gpio esp_driver_i2c esp_driver_sdmmc esp_driver_ledc
                  esp_timer esp_pm esp_system esp_psram esp_mm esp_hw_support fatfs sdmmc
    EMBED_FILES "assets/app_lockscreen.bin" "assets/app_deep_sleep.bin"
)
# Kennung für das Aufwachen aus dem Tiefschlaf: fest je App (crc32("owui_ink"))
target_compile_definitions(${COMPONENT_LIB} PRIVATE PLUS_CHARGER_INIT_ONLY=1 PLUS_APP_WAKE_MAGIC=0x4f574931u)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra
    -Wno-missing-field-initializers -Wno-unused-function -Wno-unused-variable)
