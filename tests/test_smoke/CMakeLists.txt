add_executable(test_smoke
    test_smoke.cpp
)

target_compile_definitions(test_smoke PRIVATE
    SAMPLE_VAULT_DIR="${CMAKE_SOURCE_DIR}/tests/sample_vault"
)

target_link_libraries(test_smoke PRIVATE
    miniobsidian_contracts
    miniobsidian_app_lib
    miniobsidian_data
    miniobsidian_core
    miniobsidian_ui
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Sql
    Qt6::Test
)

add_test(NAME test_smoke COMMAND test_smoke)
