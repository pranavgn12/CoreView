cmake_minimum_required(VERSION 3.20)
project(CoreView LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Build FTXUI as static archives inside this project's build directory.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(FTXUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(FTXUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(FTXUI_BUILD_DOCS OFF CACHE BOOL "" FORCE)

# Enable section-level dead-code elimination in CoreView and FTXUI.
set(CMAKE_CXX_FLAGS_RELEASE
    "${CMAKE_CXX_FLAGS_RELEASE} -ffunction-sections -fdata-sections"
    CACHE STRING "Release flags" FORCE
)

include(FetchContent)
FetchContent_Declare(
    FTXUI
    GIT_REPOSITORY https://github.com/ArthurSonzogni/FTXUI.git
    GIT_TAG v6.1.9
)
FetchContent_MakeAvailable(FTXUI)

find_package(Threads REQUIRED)

add_executable(coreview main.cpp)

target_link_libraries(coreview PRIVATE
    ftxui::component
    ftxui::dom
    ftxui::screen
    Threads::Threads
)

target_compile_options(coreview PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic>
)

# Request a fully static executable. This requires static versions of the
# compiler runtime and glibc development libraries on the build machine.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_link_options(coreview PRIVATE
        -static
        -static-libgcc
        -static-libstdc++
        -Wl,--gc-sections
    )
endif()

install(TARGETS coreview RUNTIME DESTINATION bin)
