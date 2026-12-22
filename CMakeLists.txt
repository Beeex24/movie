cmake_minimum_required(VERSION 3.24)

project(Destiny
    VERSION 0.35.0
    DESCRIPTION "Object-based multitrack video editor for Windows"
    LANGUAGES CXX)

# ---------------------------------------------------------------------------
# Global settings
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerWarnings)

option(DESTINY_BUILD_TESTS "Build unit tests" ON)
option(DESTINY_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
# Product builds (installer): refuse to start with a non-LGPL FFmpeg.
option(DESTINY_DISTRIBUTION "Build for distribution (enforces an LGPL FFmpeg at run time)" OFF)

# All executables / DLLs land in one directory so that the app runs
# directly from the build tree on Windows (FFmpeg / Qt DLLs are copied there).
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets OpenGL OpenGLWidgets)
qt_standard_project_setup()

find_package(FFmpeg REQUIRED COMPONENTS avformat avcodec avutil swscale swresample)

# nlohmann/json (MIT, header-only): system package if present, else fetched.
find_package(nlohmann_json 3.11 QUIET)
if(NOT nlohmann_json_FOUND)
    include(FetchContent)
    FetchContent_Declare(nlohmann_json
        URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
        URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
    FetchContent_MakeAvailable(nlohmann_json)
endif()

include(Miniaudio)

# ---------------------------------------------------------------------------
# Modules
# ---------------------------------------------------------------------------
add_subdirectory(third_party/lua)
add_subdirectory(src)

if(DESTINY_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
