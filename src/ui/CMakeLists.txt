add_library(miniobsidian_ui STATIC
    MainWindow.h
    MainWindow.cpp
)

target_include_directories(miniobsidian_ui PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_link_libraries(miniobsidian_ui PUBLIC
    miniobsidian_contracts
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
)
