# OWUI Ink – Firmware für Metalio E-Ink4 Plus (ESP32-S31, ESP-IDF 6.1)
cmake_minimum_required(VERSION 3.16)
set(PROJECT_VER "0.18.14")
# LVGL-Quellen holen, bevor die Komponenten (ui) eingelesen werden
include(${CMAKE_CURRENT_LIST_DIR}/cmake/lvgl.cmake)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(owui-ink)
