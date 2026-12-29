add_library(miniobsidian_core STATIC
    DefaultKnowledgeEngine.h
    DefaultKnowledgeEngine.cpp
)

target_include_directories(miniobsidian_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_link_libraries(miniobsidian_core PUBLIC
    miniobsidian_contracts
    Qt6::Core
    Qt6::Qml
)
