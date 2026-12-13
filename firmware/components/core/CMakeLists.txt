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
    src/markdown_blocks.cc
    src/eink_refresh.cc
    src/stream_filter.cc
    src/quick_actions.cc
    src/image_pipeline.cc
    third_party/cjson/cJSON.c
    third_party/stb/stb_image_impl.c)

if(ESP_PLATFORM)
    idf_component_register(SRCS ${OWUI_CORE_SRCS} INCLUDE_DIRS include PRIV_INCLUDE_DIRS third_party/cjson)
    set_source_files_properties(third_party/stb/stb_image_impl.c PROPERTIES COMPILE_OPTIONS "-w")
else()
    add_library(owui_core STATIC ${OWUI_CORE_SRCS})
    target_include_directories(owui_core PUBLIC include PRIVATE third_party/cjson)
    # cJSON ist C-Fremdcode: nicht mit -Werror der eigenen Quellen bauen
    set_source_files_properties(third_party/cjson/cJSON.c third_party/stb/stb_image_impl.c PROPERTIES COMPILE_OPTIONS "-w")
    target_compile_features(owui_core PUBLIC cxx_std_17)
endif()
