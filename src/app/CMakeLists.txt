add_library(miniobsidian_app_lib STATIC
    AiConfigStore.h
    AiConfigStore.cpp
    AppController.h
    AppController.cpp
    HttpApiAiBackend.h
    HttpApiAiBackend.cpp
    LocalCliAiBackend.h
    LocalCliAiBackend.cpp
    StubAiBackend.h
    StubAiBackend.cpp
)

target_include_directories(miniobsidian_app_lib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_link_libraries(miniobsidian_app_lib PUBLIC
    miniobsidian_contracts
    miniobsidian_data
    miniobsidian_ui
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
)

set(MINIOBSIDIAN_APP_SOURCES
    main.cpp
    app_resources.qrc
)
if(WIN32)
    enable_language(RC)
    list(APPEND MINIOBSIDIAN_APP_SOURCES app_icon.rc)
endif()

add_executable(MiniObsidian WIN32
    ${MINIOBSIDIAN_APP_SOURCES}
)

target_link_libraries(MiniObsidian PRIVATE
    miniobsidian_app_lib
    miniobsidian_data
    miniobsidian_core
    Qt6::Sql
)
