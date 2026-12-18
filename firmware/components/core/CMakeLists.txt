# Portabler Kern: wird von ESP-IDF als Komponente und vom Host-Build (host/) genutzt.
set(OWUI_CORE_SRCS
    src/sse_parser.cc
    src/sentence_splitter.cc
    src/conversation_fsm.cc
    src/markdown_media.cc
    src/i18n.cc
    src/owui_protocol.cc
    src/net_policy.cc
    src/app_controller.cc
    src/app_meeting.cc
    src/app_diag.cc
    src/app_notes.cc
    src/app_books.cc
    src/app_reminders.cc
    src/app_images.cc
    src/markdown_blocks.cc
    src/eink_refresh.cc
    src/stream_filter.cc
    src/quick_actions.cc
    src/image_pipeline.cc
    src/device_settings.cc
    src/word_suggest.cc
    src/hub_sync.cc
    src/firmware_update.cc
    src/provisioning.cc
    src/hid_keyboard.cc
    src/setup_page.cc
    src/workshop.cc
    src/app_workshop.cc
    src/app_inbox.cc
    src/offline_cache.cc
    src/reminders.cc
    src/glyphs.cc
    third_party/monocypher/monocypher.c
    third_party/monocypher/monocypher-ed25519.c
    third_party/cjson/cJSON.c
    third_party/stb/stb_image_impl.c)
# libwebp: nur Decoder, ohne SIMD/Threads (siehe third_party/libwebp/README.owui.md)
file(GLOB OWUI_WEBP_SRCS ${CMAKE_CURRENT_LIST_DIR}/third_party/libwebp/src/*/*.c)
list(APPEND OWUI_CORE_SRCS ${OWUI_WEBP_SRCS})

if(ESP_PLATFORM)
    idf_component_register(SRCS ${OWUI_CORE_SRCS} INCLUDE_DIRS include PRIV_INCLUDE_DIRS third_party/cjson third_party/libwebp third_party/monocypher)
    set_source_files_properties(third_party/stb/stb_image_impl.c ${OWUI_WEBP_SRCS} third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c PROPERTIES COMPILE_OPTIONS "-w")
    set_source_files_properties(${OWUI_WEBP_SRCS} PROPERTIES COMPILE_DEFINITIONS HAVE_CONFIG_H)
else()
    add_library(owui_core STATIC ${OWUI_CORE_SRCS})
    target_include_directories(owui_core PUBLIC include PRIVATE third_party/cjson third_party/libwebp third_party/monocypher)
    set_source_files_properties(${OWUI_WEBP_SRCS} PROPERTIES COMPILE_DEFINITIONS HAVE_CONFIG_H COMPILE_OPTIONS "-w")
    # cJSON ist C-Fremdcode: nicht mit -Werror der eigenen Quellen bauen
    set_source_files_properties(third_party/cjson/cJSON.c third_party/stb/stb_image_impl.c third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c PROPERTIES COMPILE_OPTIONS "-w")
    target_compile_features(owui_core PUBLIC cxx_std_17)
endif()
