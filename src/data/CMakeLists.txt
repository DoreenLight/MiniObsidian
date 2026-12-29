add_library(miniobsidian_data STATIC
    BaseQueryEngine.h
    BaseQueryEngine.cpp
    SqliteNoteRepository.h
    SqliteNoteRepository.cpp
    NoteSearch.cpp
    MarkdownRewrite.h
    MarkdownRewrite.cpp
)

target_include_directories(miniobsidian_data PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_link_libraries(miniobsidian_data PUBLIC
    miniobsidian_contracts
    Qt6::Core
    Qt6::Sql
)
