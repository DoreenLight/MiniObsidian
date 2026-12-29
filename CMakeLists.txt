cmake_minimum_required(VERSION 3.21)

project(MiniObsidian VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

option(MINIOBSIDIAN_ENABLE_WEBENGINE "Enable Qt WebEngine Live Preview & PDF viewer" OFF)

if(MINGW OR CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-finput-charset=UTF-8 -fexec-charset=UTF-8 -Wall -Wextra)
elseif(MSVC)
    add_compile_options(/utf-8 /W4 /wd4100 /wd4244 /wd4267)
endif()

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Sql Network Qml Test)
if(MINIOBSIDIAN_ENABLE_WEBENGINE)
    find_package(Qt6 6.8 REQUIRED COMPONENTS WebEngineWidgets WebChannel)
endif()

enable_testing()

add_subdirectory(src/contracts)
add_subdirectory(src/data)
add_subdirectory(src/core)
add_subdirectory(src/ui)
add_subdirectory(src/app)

add_subdirectory(tests/test_smoke)
add_subdirectory(tests/test_data)
add_subdirectory(tests/test_core)
