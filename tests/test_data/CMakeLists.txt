add_executable(test_data
    test_data.cpp
)

target_link_libraries(test_data PRIVATE
    miniobsidian_contracts
    miniobsidian_data
    Qt6::Core
    Qt6::Sql
    Qt6::Test
)

add_test(NAME test_data COMMAND test_data)
