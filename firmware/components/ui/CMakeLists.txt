# Bedienoberfläche (LVGL 9). Läuft auf dem Gerät, im PC-Simulator und als WebAssembly im Hub.
set(OWUI_UI_SRCS
    src/fonts.cc
    src/theme.cc
    src/ui.cc
    src/ui_conversation.cc
    src/ui_keyboard.cc
    src/ui_reader.cc
    src/ui_lookup.cc
    src/ui_notes.cc
    src/ui_inbox.cc
    src/ui_reminders.cc
    src/ui_hubsync.cc
    src/ui_start.cc
    src/ui_workshop.cc
    src/ui_screens.cc
    src/ui_settings.cc)

if(ESP_PLATFORM)
    file(GLOB_RECURSE _lv_src "${OWUI_LVGL_DIR}/src/*.c")
    idf_component_register(
        SRCS ${OWUI_UI_SRCS} src/fonts_embed_idf.c ${_lv_src}
        INCLUDE_DIRS include config "${OWUI_LVGL_DIR}"
        REQUIRES core
        EMBED_FILES assets/fonts/Inter-Regular.ttf assets/fonts/Inter-SemiBold.ttf assets/fonts/NotoEmoji-Subset.ttf)
    target_compile_definitions(${COMPONENT_LIB} PUBLIC LV_CONF_INCLUDE_SIMPLE=1)
    set_source_files_properties(${_lv_src} PROPERTIES COMPILE_OPTIONS "-w")
    # Version wie die Firmware (PROJECT_VER aus firmware/CMakeLists.txt)
    set_source_files_properties(src/ui_settings.cc src/ui_hubsync.cc PROPERTIES COMPILE_DEFINITIONS "OWUI_VERSION=\"${PROJECT_VER}\"")
else()
    # Schriften als C-Arrays einbetten (auf dem Gerät übernimmt das EMBED_FILES)
    set(_gen "${CMAKE_CURRENT_BINARY_DIR}/fonts_embed_gen.c")
    set(_gen_body "#include <stddef.h>\n")
    foreach(_pair "Inter-Regular:regular" "Inter-SemiBold:semibold" "NotoEmoji-Subset:emoji")
        string(REPLACE ":" ";" _pair "${_pair}")
        list(GET _pair 0 _f)
        list(GET _pair 1 _lf)
        file(READ "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/${_f}.ttf" _hex HEX)
        string(LENGTH "${_hex}" _len)
        math(EXPR _bytes "${_len} / 2")
        string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _arr "${_hex}")
        string(APPEND _gen_body "static const unsigned char k_${_lf}[] = {${_arr}};\n"
            "const unsigned char* owui_font_${_lf}(size_t* len) { *len = ${_bytes}; return k_${_lf}; }\n")
    endforeach()
    # Nur bei geändertem Inhalt schreiben (sonst baut alles neu). Bewusst ohne configure_file:
    # das setzt Dateirechte und scheitert, wenn die Datei einem anderen Nutzer gehört.
    set(_old "")
    if(EXISTS "${_gen}")
        file(READ "${_gen}" _old)
    endif()
    if(NOT _old STREQUAL _gen_body)
        file(WRITE "${_gen}" "${_gen_body}")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Inter-Regular.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/Inter-SemiBold.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/NotoEmoji-Subset.ttf")

    add_library(owui_ui STATIC ${OWUI_UI_SRCS} "${_gen}")
    target_include_directories(owui_ui PUBLIC include)
    target_link_libraries(owui_ui PUBLIC owui_core lvgl)
    target_compile_features(owui_ui PUBLIC cxx_std_17)
    # Simulator/WebAssembly: Version aus der Datei VERSION im Repo
    set(_ver_file "${CMAKE_CURRENT_SOURCE_DIR}/../../../VERSION")
    if(EXISTS "${_ver_file}")
        file(STRINGS "${_ver_file}" _ver LIMIT_COUNT 1)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_ver_file}")
        set_source_files_properties(src/ui_settings.cc src/ui_hubsync.cc PROPERTIES COMPILE_DEFINITIONS "OWUI_VERSION=\"${_ver}\"")
    endif()
endif()
