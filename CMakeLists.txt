cmake_minimum_required(VERSION 3.28)
project(superfar VERSION 0.9.9 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# A package builds what it ships: no tests unless asked not to leave them
# out, and a warning a newer compiler invents does not stop a release
# that is already published. Development and CI turn SUPERFAR_WERROR on.
option(BUILD_TESTING "Build the tests (needs Qt Test)" ON)
option(SUPERFAR_WERROR "Treat compiler warnings as errors" OFF)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets DBus)
find_package(PkgConfig REQUIRED)
# gio-unix is GLib's own header set for desktop entries (GDesktopAppInfo),
# not another library.
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0>=2.74 gio-unix-2.0)
# Sandboxed image decoding for the preview (see CLAUDE.md, Dependencies).
pkg_check_modules(GLYCIN REQUIRED IMPORTED_TARGET glycin-2)

qt_standard_project_setup()

add_compile_options(-Wall -Wextra -Wpedantic)
if(SUPERFAR_WERROR)
  add_compile_options(-Werror)
endif()
# GLib headers use "signals" as an identifier, so Qt keywords are off.
add_compile_definitions(QT_NO_KEYWORDS)

add_subdirectory(src/core)
add_subdirectory(src/app)

if(BUILD_TESTING)
  find_package(Qt6 6.5 REQUIRED COMPONENTS Test)
  enable_testing()
  add_subdirectory(tests)
endif()
