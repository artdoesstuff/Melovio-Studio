cmake_minimum_required(VERSION 3.22)
project(MelovioStudio VERSION 1.6.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/utf-8 /bigobj)
endif()
if(WIN32)
    add_compile_definitions(NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()

option(MELOVIO_BUILD_TESTS "Build headless C++20 engine & format unit tests" ON)
option(MELOVIO_BUILD_APP   "Build Melovio Studio SDL3 + Dear ImGui application" ON)

include(FetchContent)
find_package(Threads REQUIRED)

# 1. Wauvio-CPP (Header-only audio backend — third-party)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/wauvio/wauvio.hpp")
    set(WAUVIO_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/wauvio")
else()
    FetchContent_Declare(
        wauvio_cpp
        GIT_REPOSITORY https://github.com/artdoesstuff/Wauvio-CPP.git
        GIT_TAG        main
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(wauvio_cpp)
    set(WAUVIO_INCLUDE_DIR "${wauvio_cpp_SOURCE_DIR}")
endif()

add_library(wauvio_wauvio INTERFACE)
add_library(wauvio::wauvio ALIAS wauvio_wauvio)
target_include_directories(wauvio_wauvio SYSTEM INTERFACE "${WAUVIO_INCLUDE_DIR}")
if(WIN32)
    target_link_libraries(wauvio_wauvio INTERFACE winmm)
endif()

# 2. Cask (Single-header C++17/20 binary serialization — third-party)
add_library(cask_cask INTERFACE)
add_library(cask::cask ALIAS cask_cask)
target_include_directories(cask_cask SYSTEM INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cask")
target_compile_definitions(cask_cask INTERFACE
    CASK_MAX_FILE_BYTES=536870912u
    CASK_MAX_COLLECTION_ELEMENTS=67108864u
)

# 3. Core Engine Library (Headless, RT-safe audio core + importers + DSP + workers + Cask serializer)
file(GLOB MELOVIO_MANUAL CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/docs/manual/*.md")
add_custom_command(
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/manual_data.cpp"
    COMMAND "${CMAKE_COMMAND}" "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/manual_data.cpp" "-DDIR=${CMAKE_CURRENT_SOURCE_DIR}/docs/manual"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_manual.cmake"
    DEPENDS ${MELOVIO_MANUAL} cmake/embed_manual.cmake
    COMMENT "Building the documentation in"
    VERBATIM
)
add_library(melovio_engine STATIC
    "${CMAKE_CURRENT_BINARY_DIR}/manual_data.cpp"
    src/state/Manual.cpp
    src/engine/EngineBridge.cpp
    src/engine/MixGraph.cpp
    src/engine/AudioImporter.cpp
    src/engine/VocalRenderWorker.cpp
    src/engine/InstrumentFactory.cpp
    src/engine/MidiRenderWorker.cpp
    src/engine/MidiFileIO.cpp
    src/engine/OfflineExporter.cpp
    src/engine/ScoreBridge.cpp
    src/dsp/PeakCacheWorker.cpp
    src/dsp/StftWorker.cpp
    src/dsp/LiveAnalyzers.cpp
    src/state/ProjectSerializer.cpp
    src/state/SongEdit.cpp
    src/state/VisualGraph.cpp
    src/state/MaslSourcePatcher.cpp
    src/state/MaslTimelineModel.cpp
    src/state/MaslMotion.cpp
    src/engine/MaslVideoExporter.cpp
    src/platform/ChildProcess.cpp
    src/state/ThemeSpec.cpp
    src/state/SourceParams.cpp
    src/state/SceneEdit.cpp
    src/state/MaslArrange.cpp
    src/state/ScenePart.cpp
    src/app/Settings.cpp
    src/app/Recovery.cpp
    src/app/DiscordPresence.cpp
)
target_include_directories(melovio_engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(melovio_engine PUBLIC wauvio::wauvio cask::cask Threads::Threads)
if(MSVC)
    target_compile_options(melovio_engine PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:/FI${CMAKE_CURRENT_SOURCE_DIR}/src/platform/WindowsFirst.hpp>")
endif()
if(MSVC)
    target_compile_options(melovio_engine PRIVATE /W4 /Z7)
else()
    target_compile_options(melovio_engine PRIVATE -Wall -Wextra)
endif()

# 4. Melovio Studio Application (SDL3 + Dear ImGui docking + OpenGL 3.3 + MASL animation engine)
if(MELOVIO_BUILD_APP)
    find_package(OpenGL REQUIRED)

    # Third-party MASL Animation Engine (untouched; builds static `melovio` library target)
    set(MASL_BUILD_PLAYER OFF CACHE BOOL "" FORCE)
    set(MASL_BUILD_TOOLS  OFF CACHE BOOL "" FORCE)
    set(MASL_BUILD_TESTS  OFF CACHE BOOL "" FORCE)
    add_subdirectory(third_party/masl EXCLUDE_FROM_ALL)

    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG        release-3.2.8
        GIT_SHALLOW    TRUE
    )
    FetchContent_Declare(
        imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG        docking
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(SDL3 imgui)

    add_library(imgui_docking STATIC
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_demo.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
    )
    target_include_directories(imgui_docking SYSTEM PUBLIC
        ${imgui_SOURCE_DIR}
        ${imgui_SOURCE_DIR}/backends
    )
    target_link_libraries(imgui_docking PUBLIC SDL3::SDL3 OpenGL::GL)
    target_compile_definitions(imgui_docking PUBLIC IMGUI_DEFINE_MATH_OPERATORS)

    add_executable(melovio_studio
        src/main.cpp
        src/app/Theme.cpp
        src/app/Dockspace.cpp
        src/app/FileDialogs.cpp
        src/app/GlTexture2D.cpp
        src/engine/AudioDeviceSDL3.cpp
        src/ui/TransportBar.cpp
        src/ui/AudioSettingsModal.cpp
        src/ui/TimelineView.cpp
        src/ui/VocalEditorView.cpp
        src/ui/MidiEditorView.cpp
        src/ui/VoiceCreatorView.cpp
        src/ui/RetunePanel.cpp
        src/ui/ThemePanel.cpp
        src/ui/ShellWindows.cpp
        src/ui/SpectralEditorView.cpp
        src/ui/MixerView.cpp
        src/ui/SoundViews.cpp
        src/ui/ScoreView.cpp
        src/ui/ComposeViews.cpp
        src/ui/MasterViews.cpp
        src/ui/MaslStudioView.cpp
        src/ui/MaslTimelinePanel.cpp
        src/ui/MaslScenePanel.cpp
        src/ui/MaslStagePanel.cpp
        src/ui/MaslMotionPanel.cpp
        src/ui/ScenePartView.cpp
        src/ui/VideoExportPanel.cpp
        src/ui/NodeGraphView.cpp
        src/ui/ExportModal.cpp
        src/ui/SliderWidgets.cpp
        src/ui/CodeEditor.cpp
        src/ui/DslDocs.cpp
    )
    target_include_directories(melovio_studio PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    FetchContent_GetProperties(stb SOURCE_DIR melovio_stb_dir)     # fetched by MASL
    target_include_directories(melovio_studio SYSTEM PRIVATE "${melovio_stb_dir}")
    target_compile_definitions(melovio_studio PRIVATE MELOVIO_STUDIO_VERSION="${PROJECT_VERSION}")
    target_link_libraries(melovio_studio PRIVATE
        melovio_engine
        melovio
        SDL3::SDL3
        imgui_docking
        OpenGL::GL
    )
    if(MSVC)
        target_compile_options(melovio_studio PRIVATE /W4)
    else()
        target_compile_options(melovio_studio PRIVATE -Wall -Wextra)
    endif()
endif()

# 5. Headless Unit Tests
if(MELOVIO_BUILD_TESTS)
    enable_testing()
    set(melovio_tests phase1_engine_test phase2_timeline_test full_suite_test project_format_test mixing_test writing_test features_test shell_test editing_test arrange_test motion_test manual_test)
    if(MELOVIO_BUILD_APP)
        list(APPEND melovio_tests interface_test)
    endif()
    foreach(t ${melovio_tests})
        add_executable(melovio_${t} tests/${t}.cpp)
        target_link_libraries(melovio_${t} PRIVATE melovio_engine)
        if(MSVC)
            target_compile_options(melovio_${t} PRIVATE /W4)
            target_sources(melovio_${t} PRIVATE tests/crash_trace.cpp)
            target_compile_options(melovio_${t} PRIVATE /Z7)
            target_link_options(melovio_${t} PRIVATE /DEBUG /OPT:REF /OPT:ICF)
            target_link_libraries(melovio_${t} PRIVATE dbghelp)
        else()
            target_compile_options(melovio_${t} PRIVATE -Wall -Wextra)
        endif()
        add_test(NAME ${t} COMMAND melovio_${t} WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    endforeach()
    target_compile_definitions(melovio_manual_test PRIVATE MELOVIO_MANUAL_DIR="${CMAKE_CURRENT_SOURCE_DIR}/docs/manual")
    target_compile_definitions(melovio_writing_test PRIVATE MELOVIO_WAUVIO_DIR="${WAUVIO_INCLUDE_DIR}")
    if(TARGET melovio)
        target_link_libraries(melovio_features_test PRIVATE melovio)
        target_compile_definitions(melovio_features_test PRIVATE MELOVIO_HAS_MASL=1)
        target_link_libraries(melovio_manual_test PRIVATE melovio)
        target_compile_definitions(melovio_manual_test PRIVATE MELOVIO_HAS_MASL=1)
        target_link_libraries(melovio_editing_test PRIVATE melovio)
        target_link_libraries(melovio_motion_test PRIVATE melovio)
        target_compile_definitions(melovio_motion_test PRIVATE MELOVIO_HAS_MASL=1)
        target_compile_definitions(melovio_editing_test PRIVATE MELOVIO_HAS_MASL=1)
    endif()
    if(MELOVIO_BUILD_APP)
        target_sources(melovio_interface_test PRIVATE src/app/Theme.cpp src/app/GlTexture2D.cpp src/ui/CodeEditor.cpp)
        target_include_directories(melovio_interface_test SYSTEM PRIVATE "${melovio_stb_dir}")
        target_compile_definitions(melovio_interface_test PRIVATE MELOVIO_TEST_FONTS="${imgui_SOURCE_DIR}/misc/fonts")
        target_link_libraries(melovio_interface_test PRIVATE melovio imgui_docking SDL3::SDL3 OpenGL::GL)
    endif()
endif()

if(MELOVIO_BUILD_TESTS)
    set_tests_properties(${melovio_tests} PROPERTIES TIMEOUT 600)
    if(WIN32 AND TARGET melovio_interface_test AND TARGET SDL3-shared)
        # Windows looks for it beside the program, and without it shows a message that stops a build server for good.
        add_custom_command(TARGET melovio_interface_test POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL3-shared> $<TARGET_FILE_DIR:melovio_interface_test>)
    endif()
endif()
