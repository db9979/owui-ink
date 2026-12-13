# Virtuelles Gerät: core + ui als WebAssembly (Emscripten).
#   emcmake cmake -S web/device -B build/device -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/device
# Ergebnis: build/device/dist/ (owui_device.js, owui_device.wasm und die Seite) → Hub unter /device/
cmake_minimum_required(VERSION 3.16)
project(owui_ink_device C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT EMSCRIPTEN)
    message(FATAL_ERROR "Bitte mit emcmake konfigurieren (Emscripten)")
endif()

set(FW ${CMAKE_CURRENT_SOURCE_DIR}/../../firmware)
add_compile_options(-Wall -Wextra -Werror)
add_subdirectory(${FW}/components/core core)
include(${FW}/cmake/lvgl.cmake)
owui_add_lvgl_library(${FW}/components/ui/config)
add_subdirectory(${FW}/components/ui ui)

set(DIST ${CMAKE_CURRENT_BINARY_DIR}/dist)
add_executable(owui_device device_main.cc)
set(OWUI_DEVICE_VERSION "dev")
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../../VERSION)
  file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/../../VERSION OWUI_DEVICE_VERSION LIMIT_COUNT 1)
endif()
target_compile_definitions(owui_device PRIVATE OWUI_VERSION="${OWUI_DEVICE_VERSION}")
target_link_libraries(owui_device owui_ui)
set_target_properties(owui_device PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${DIST})
target_link_options(owui_device PRIVATE
    -sMODULARIZE=1
    -sEXPORT_NAME=createOwuiDevice
    -sENVIRONMENT=web
    -sALLOW_MEMORY_GROWTH=1
    -sINITIAL_MEMORY=33554432
    -sSTACK_SIZE=1048576
    -sEXPORTED_FUNCTIONS=_malloc,_free
    -sEXPORTED_RUNTIME_METHODS=ccall,UTF8ToString,HEAPU8
    --js-library ${CMAKE_CURRENT_SOURCE_DIR}/device_lib.js)
set_property(TARGET owui_device APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/device_lib.js)

# Seite neben die WebAssembly-Dateien legen
foreach(f index.html device.js device.css)
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/page/${f} ${DIST}/${f} COPYONLY)
endforeach()
