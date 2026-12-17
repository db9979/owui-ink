# bt_audio: I2S-Duplex und AT-Start des BT-Audio-Chips (nach dem MIT-Code des Herstellers, siehe README.owui.md)
idf_component_register(SRCS "bt_audio.cc"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_driver_i2s esp_driver_uart esp_driver_gpio esp_timer freertos)
