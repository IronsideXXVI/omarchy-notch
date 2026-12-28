cmake_minimum_required(VERSION 3.20)
project(omarchy_notch_hypr VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBDRM REQUIRED IMPORTED_TARGET libdrm)

option(BUILD_HYPR_PLUGIN "Build the Hyprland shared library plugin" ON)
option(BUILD_TESTS "Build C++ unit tests" ON)

if(BUILD_HYPR_PLUGIN)
    pkg_check_modules(HYPRLAND REQUIRED IMPORTED_TARGET hyprland)
    pkg_check_modules(AQUAMARINE REQUIRED IMPORTED_TARGET aquamarine)
    pkg_check_modules(LUA REQUIRED IMPORTED_TARGET lua)

    add_library(omarchy-notch-hypr SHARED
        src/main.cpp
    )

    set_target_properties(omarchy-notch-hypr PROPERTIES
        PREFIX ""
        OUTPUT_NAME "omarchy-notch-hypr"
    )

    target_include_directories(omarchy-notch-hypr PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_link_libraries(omarchy-notch-hypr PRIVATE
        PkgConfig::HYPRLAND
        PkgConfig::AQUAMARINE
        PkgConfig::LIBDRM
        PkgConfig::LUA
    )

    target_compile_options(omarchy-notch-hypr PRIVATE
        -Wall
        -Wextra
        -Wno-unused-parameter
        -DWLR_USE_UNSTABLE
    )
endif()

if(BUILD_TESTS)
    enable_testing()

    add_executable(test_notch_math
        tests/test_notch_math.cpp
    )

    target_include_directories(test_notch_math PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_link_libraries(test_notch_math PRIVATE
        PkgConfig::LIBDRM
    )

    target_compile_options(test_notch_math PRIVATE
        -Wall
        -Wextra
        -Wpedantic
    )

    add_test(NAME notch_math COMMAND test_notch_math)
endif()
