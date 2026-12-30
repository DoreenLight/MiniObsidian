cmake_minimum_required(VERSION 3.21)

project(MiniObsidian VERSION 3.3.0 LANGUAGES CXX)

add_compile_definitions(MINIOBSIDIAN_VERSION="${PROJECT_VERSION}")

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

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Sql Network Qml)
if(MINIOBSIDIAN_ENABLE_WEBENGINE)
    find_package(Qt6 6.8 REQUIRED COMPONENTS WebEngineWidgets WebChannel)
endif()

add_subdirectory(src/contracts)
add_subdirectory(src/data)
add_subdirectory(src/core)
add_subdirectory(src/ui)
add_subdirectory(src/app)

include(GNUInstallDirs)
install(TARGETS MiniObsidian
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/sample_vault")
    install(DIRECTORY tests/sample_vault
        DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
endif()
install(FILES README.md LICENSE
    DESTINATION .
)

set(CPACK_PACKAGE_NAME "MiniObsidian")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_GENERATOR "ZIP")
include(CPack)
