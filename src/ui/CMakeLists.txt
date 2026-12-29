set(MINIOBSIDIAN_UI_SOURCES
    MainWindow.h
    MainWindow.cpp
    AiSessionsPanel.h
    AiSessionsPanel.cpp
    WorkspaceArea.h
    WorkspaceArea.cpp
    HotkeyManager.h
    HotkeyManager.cpp
    BaseViewWidget.h
    BaseViewWidget.cpp
    NoteTab.h
    NoteTab.cpp
    OutlinePanel.h
    OutlinePanel.cpp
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
    JournalCalendarWidget.h
    JournalCalendarWidget.cpp
    Theme.h
    ../../resources/themes.qrc
)

if(MINIOBSIDIAN_ENABLE_WEBENGINE)
    list(APPEND MINIOBSIDIAN_UI_SOURCES
        WebNoteEditor.h
        WebNoteEditor.cpp
    )
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../resources/editor.qrc")
        list(APPEND MINIOBSIDIAN_UI_SOURCES ../../resources/editor.qrc)
    endif()
endif()

add_library(miniobsidian_ui STATIC
    ${MINIOBSIDIAN_UI_SOURCES}
)

target_include_directories(miniobsidian_ui PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_link_libraries(miniobsidian_ui PUBLIC
    miniobsidian_contracts
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
)

if(MINIOBSIDIAN_ENABLE_WEBENGINE)
    target_link_libraries(miniobsidian_ui PUBLIC
        Qt6::WebEngineWidgets
        Qt6::WebChannel
    )
    target_compile_definitions(miniobsidian_ui PUBLIC MINIOBSIDIAN_HAS_WEBENGINE=1)
endif()
