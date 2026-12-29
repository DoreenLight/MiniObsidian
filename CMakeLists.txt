cmake_minimum_required(VERSION 3.21)

project(MiniObsidian VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

if(MINGW OR CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-finput-charset=UTF-8 -fexec-charset=UTF-8 -Wall -Wextra)
endif()

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Sql Network Qml Test)

enable_testing()

add_subdirectory(src/contracts)
add_subdirectory(src/data)
add_subdirectory(src/core)
add_subdirectory(src/ui)
add_subdirectory(src/app)

add_subdirectory(tests/test_smoke)
add_subdirectory(tests/test_data)
add_subdirectory(tests/test_core)
