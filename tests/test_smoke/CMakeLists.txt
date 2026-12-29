add_executable(test_smoke
    test_smoke.cpp
)

target_link_libraries(test_smoke PRIVATE
    miniobsidian_contracts
    miniobsidian_data
    miniobsidian_core
    Qt6::Core
    Qt6::Sql
    Qt6::Test
)

add_test(NAME test_smoke COMMAND test_smoke)
