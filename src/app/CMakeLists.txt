add_executable(MiniObsidian
    main.cpp
    AppController.h
    AppController.cpp
    StubAiBackend.h
    StubAiBackend.cpp
)

target_link_libraries(MiniObsidian PRIVATE
    miniobsidian_contracts
    miniobsidian_data
    miniobsidian_core
    miniobsidian_ui
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Sql
    Qt6::Network
)
