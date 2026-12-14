cmake_minimum_required(VERSION 3.15)
project(open_ag_patcher_cpp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_executable(open_ag_patcher
    src/main.cpp
    src/cli.cpp
    src/console.cpp
    src/platform.cpp
    src/fileutil.cpp
    src/atomic.cpp
    src/sha256.cpp
    src/json.cpp
    src/bytepattern.cpp
    src/version.cpp
    src/update.cpp
    src/captcha.cpp
    src/prompts.cpp
    src/ide.cpp
    src/agy.cpp
    src/manager.cpp
    src/vscode.cpp
)

target_include_directories(open_ag_patcher PRIVATE src)

if(WIN32)
    target_link_libraries(open_ag_patcher PRIVATE shell32 advapi32)
elseif(NOT APPLE)
    # std::filesystem needs libstdc++fs on older GCC (< 9); harmless to link.
    include(CheckCXXSourceCompiles)
    check_cxx_source_compiles(
        "#include <filesystem>\nint main(){return std::filesystem::exists(\".\");}"
        FS_NO_EXTRA_LIB)
    if(NOT FS_NO_EXTRA_LIB)
        target_link_libraries(open_ag_patcher PRIVATE stdc++fs)
    endif()
endif()

# POSIX needs pthread for std::thread (sleep between retries).
find_package(Threads REQUIRED)
target_link_libraries(open_ag_patcher PRIVATE Threads::Threads)
