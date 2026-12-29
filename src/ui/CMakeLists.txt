add_library(miniobsidian_ui STATIC
    MainWindow.h
    MainWindow.cpp
    NoteTab.h
    NoteTab.cpp
    MarkdownRenderer.h
    MarkdownRenderer.cpp
    MarkdownHighlighter.h
    MarkdownHighlighter.cpp
    ThemeManager.h
    ThemeManager.cpp
    FuzzyMatch.h
    GraphView.h
    GraphView.cpp
    Icons.h
    Icons.cpp
    Theme.h
    ../../resources/themes.qrc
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
