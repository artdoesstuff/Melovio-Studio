cmake_minimum_required(VERSION 3.16)
project(melovio VERSION 1.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(OpenGL REQUIRED)
include(FetchContent)

FetchContent_Declare(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG master
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(stb)

set(MINIAUDIO_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(MINIAUDIO_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
set(MINIAUDIO_BUILD_TOOLS    OFF CACHE BOOL "" FORCE)
set(MINIAUDIO_NO_EXTRA_NODES ON  CACHE BOOL "" FORCE)
FetchContent_Declare(
    miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG 0.11.26
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(miniaudio)

add_library(melovio STATIC
    src/masl_c_api.cpp
    src/audio/masl_audio.cpp
    src/audio/masl_stb_vorbis.c
    src/audio/masl_vorbis_backend.cpp
    src/compiler/compiler.cpp
    src/compiler/mssl.cpp
    src/compiler/pack.cpp
    src/compiler/sdf3d.cpp
    src/font/masl_font.cpp
    src/sim/physics.cpp
    src/sim/scene.cpp
    src/vm/vm.cpp
    src/backends/gl/masl_gl.cpp
)

target_include_directories(melovio
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${stb_SOURCE_DIR}
)

target_link_libraries(melovio PUBLIC OpenGL::GL miniaudio)

if(UNIX AND NOT APPLE)
    target_link_libraries(melovio PUBLIC dl pthread)
endif()

option(MASL_BUILD_PLAYER "Build the GLFW live-reload player" ON)
option(MASL_BUILD_TOOLS  "Build the headless CLI exporter"   ON)
option(MASL_BUILD_TESTS  "Build VM and golden-frame tests"   ON)

if(MASL_BUILD_PLAYER OR MASL_BUILD_TOOLS)
    find_package(glfw3 3.3 QUIET)
    if(NOT glfw3_FOUND)
        FetchContent_Declare(
            glfw
            GIT_REPOSITORY https://github.com/glfw/glfw.git
            GIT_TAG 3.4
            GIT_SHALLOW TRUE
        )
        set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
        set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
        set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(glfw)
    endif()
endif()

if(MASL_BUILD_PLAYER)
    add_executable(masl_player examples/masl_player.cpp)
    target_link_libraries(masl_player PRIVATE melovio glfw)
endif()

if(MASL_BUILD_TOOLS)
    add_executable(masl_export tools/masl_export.cpp)
    target_link_libraries(masl_export PRIVATE melovio glfw)
    target_include_directories(masl_export PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
endif()

if(MASL_BUILD_TESTS)
    enable_testing()
    add_executable(masl_vm_tests tests/test_vm.cpp)
    target_link_libraries(masl_vm_tests PRIVATE melovio)
    target_include_directories(masl_vm_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    add_test(NAME masl_vm_tests
             COMMAND masl_vm_tests
             WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})

    if(MASL_BUILD_TOOLS)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_FOUND)
            add_test(NAME masl_golden_render_tests
                     COMMAND ${Python3_EXECUTABLE}
                             ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_golden_tests.py
                             --exporter $<TARGET_FILE:masl_export>
                     WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
        endif()
    endif()
endif()
