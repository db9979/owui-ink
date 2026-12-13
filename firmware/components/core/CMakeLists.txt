# Portabler Kern: wird von ESP-IDF als Komponente und vom Host-Build (host/) genutzt.
set(OWUI_CORE_SRCS
    src/sse_parser.cc
    src/sentence_splitter.cc
    src/conversation_fsm.cc
    src/markdown_media.cc
    src/i18n.cc)

if(ESP_PLATFORM)
    idf_component_register(SRCS ${OWUI_CORE_SRCS} INCLUDE_DIRS include)
else()
    add_library(owui_core STATIC ${OWUI_CORE_SRCS})
    target_include_directories(owui_core PUBLIC include)
    target_compile_features(owui_core PUBLIC cxx_std_17)
endif()
