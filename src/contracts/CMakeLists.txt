add_library(miniobsidian_contracts STATIC
    VaultModels.h
    Frontmatter.h
    Frontmatter.cpp
    INoteRepository.h
    IKnowledgeEngine.h
    IAiBackend.h
    Contracts.cpp
)

target_include_directories(miniobsidian_contracts PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_link_libraries(miniobsidian_contracts PUBLIC
    Qt6::Core
)
