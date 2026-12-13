# LVGL einbinden – gleiche Version für PC-Simulator, WebAssembly und Gerät.
# Holt die Quellen einmalig von GitHub (die Espressif-Registry wird nicht gebraucht).
set(OWUI_LVGL_VERSION "v9.5.0" CACHE STRING "LVGL-Version")
include(FetchContent)
FetchContent_Declare(owui_lvgl
    GIT_REPOSITORY https://github.com/lvgl/lvgl.git
    GIT_TAG ${OWUI_LVGL_VERSION}
    GIT_SHALLOW TRUE)
FetchContent_GetProperties(owui_lvgl)
if(NOT owui_lvgl_POPULATED)
    if(POLICY CMP0169)
        cmake_policy(SET CMP0169 OLD)  # FetchContent_Populate ohne add_subdirectory
    endif()
    FetchContent_Populate(owui_lvgl)
endif()
set(OWUI_LVGL_DIR "${owui_lvgl_SOURCE_DIR}" CACHE INTERNAL "LVGL-Quellen")

# Statische LVGL-Bibliothek für PC und WebAssembly (auf dem Gerät baut die ui-Komponente LVGL mit).
function(owui_add_lvgl_library conf_dir)
    file(GLOB_RECURSE _lv_src "${OWUI_LVGL_DIR}/src/*.c")
    add_library(lvgl STATIC ${_lv_src})
    target_include_directories(lvgl PUBLIC "${OWUI_LVGL_DIR}" "${conf_dir}")
    target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE=1)
    target_compile_options(lvgl PRIVATE -w)
endfunction()
