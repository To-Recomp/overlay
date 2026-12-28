# SPDX-License-Identifier: MIT
#
# torecomp_overlay: the Dear ImGui overlay over the program's SDL3 window (OpenGL 3.3 core), built from the core
# library (src/core). Dear ImGui is private: the program never sees it.

option(TOREC_FETCH_SDL3 "Download and build SDL3 with FetchContent instead of using an installed one" OFF)

# SDL3, resolved in order from: FetchContent (TOREC_FETCH_SDL3=ON: CI, or no system SDL3); find_package(SDL3 CONFIG)
# (vcpkg, SDL3 release archives, distro packages); pkg-config (sdl3.pc). A program that already has an SDL3 target
# (it added the library itself before this directory) keeps it.
if(NOT TARGET torecomp_sdl3)
    set(TOREC_SDL3_TARGET "")
    if(TARGET SDL3::SDL3)
        set(TOREC_SDL3_TARGET SDL3::SDL3)
    elseif(TOREC_FETCH_SDL3)
        include(FetchContent)
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
        set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
        set(SDL_TESTS OFF CACHE BOOL "" FORCE)
        set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(SDL3
            GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
            GIT_TAG release-3.2.28
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(SDL3)
        set(TOREC_SDL3_TARGET SDL3::SDL3-static)
    else()
        find_package(SDL3 CONFIG QUIET)
        if(TARGET SDL3::SDL3)
            set(TOREC_SDL3_TARGET SDL3::SDL3)
        elseif(TARGET SDL3::SDL3-shared)
            set(TOREC_SDL3_TARGET SDL3::SDL3-shared)
        else()
            find_package(PkgConfig QUIET)
            if(PkgConfig_FOUND)
                pkg_check_modules(SDL3_PC QUIET IMPORTED_TARGET sdl3)
                if(SDL3_PC_FOUND)
                    set(TOREC_SDL3_TARGET PkgConfig::SDL3_PC)
                endif()
            endif()
        endif()
    endif()
    if(NOT TOREC_SDL3_TARGET)
        message(FATAL_ERROR "SDL3 not found: install it (CMake package or sdl3.pc), or configure with -DTOREC_FETCH_SDL3=ON")
    endif()
    add_library(torecomp_sdl3 INTERFACE)
    target_link_libraries(torecomp_sdl3 INTERFACE ${TOREC_SDL3_TARGET})
endif()

# Dear ImGui with its SDL3 backend and the renderers asked for. The OpenGL backend loads the GL entry points itself
# (imgui_impl_opengl3_loader.h): nothing to wire, no GL library to link. The Vulkan one links Vulkan::Vulkan (the
# program's, when it found it already).
include(FetchContent)
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.92.5
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(imgui)
set(TOREC_IMGUI_ROOT ${imgui_SOURCE_DIR})

add_library(torecomp_imgui STATIC
    ${TOREC_IMGUI_ROOT}/imgui.cpp
    ${TOREC_IMGUI_ROOT}/imgui_draw.cpp
    ${TOREC_IMGUI_ROOT}/imgui_tables.cpp
    ${TOREC_IMGUI_ROOT}/imgui_widgets.cpp
    ${TOREC_IMGUI_ROOT}/backends/imgui_impl_sdl3.cpp
)
target_include_directories(torecomp_imgui PUBLIC ${TOREC_IMGUI_ROOT} ${TOREC_IMGUI_ROOT}/backends)
set(TOREC_BACKEND_SOURCES "")
if(TOREC_OVERLAY_OPENGL)
    target_sources(torecomp_imgui PRIVATE ${TOREC_IMGUI_ROOT}/backends/imgui_impl_opengl3.cpp)
    list(APPEND TOREC_BACKEND_SOURCES backend_opengl.cpp)
endif()
if(TOREC_OVERLAY_VULKAN)
    if(NOT TARGET Vulkan::Vulkan)
        find_package(Vulkan REQUIRED)
    endif()
    target_sources(torecomp_imgui PRIVATE ${TOREC_IMGUI_ROOT}/backends/imgui_impl_vulkan.cpp)
    target_link_libraries(torecomp_imgui PUBLIC Vulkan::Vulkan)
    list(APPEND TOREC_BACKEND_SOURCES backend_vulkan.cpp)
endif()
# No demo window, no file access (the overlay keeps no .ini and no log).
target_compile_definitions(torecomp_imgui PUBLIC IMGUI_DISABLE_DEMO_WINDOWS IMGUI_DISABLE_FILE_FUNCTIONS)
target_link_libraries(torecomp_imgui PUBLIC torecomp_sdl3 ${CMAKE_DL_LIBS})  # the GL loader dlopens the system's GL
if(MINGW)
    target_link_libraries(torecomp_imgui PUBLIC imm32)
endif()
# For packagers: Dear ImGui's licence (MIT) goes next to the binaries.
set(TOREC_IMGUI_LICENSE "" CACHE FILEPATH "Dear ImGui's LICENSE.txt, to ship next to the binaries" FORCE)
if(EXISTS ${TOREC_IMGUI_ROOT}/LICENSE.txt)
    set(TOREC_IMGUI_LICENSE ${TOREC_IMGUI_ROOT}/LICENSE.txt CACHE FILEPATH
        "Dear ImGui's LICENSE.txt, to ship next to the binaries" FORCE)
endif()

# The overlay's fonts (Source Sans 3 Regular and Semibold, subset to the Latin alphabets and renamed "Overlay Sans" as its SIL OFL 1.1 asks of a modified version: assets/OFL.txt;
# the Lucide icon glyphs it draws, ISC: assets/LICENSE-lucide.txt) are
# turned into C arrays at configure time, so no generated file is committed and no tool is needed on the build machine.
set(TOREC_FONT_INC "")
foreach(entry Regular:OverlaySans-Regular Semibold:OverlaySans-Semibold Icons:OverlayIcons)
    string(REPLACE ":" ";" entry_parts "${entry}")
    list(GET entry_parts 0 face)
    list(GET entry_parts 1 file)
    set(TOREC_FONT_FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/${file}.ttf)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${TOREC_FONT_FILE})
    file(READ ${TOREC_FONT_FILE} TOREC_FONT_HEX HEX)
    string(LENGTH "${TOREC_FONT_HEX}" TOREC_FONT_HEX_LENGTH)
    math(EXPR TOREC_FONT_BYTES "${TOREC_FONT_HEX_LENGTH} / 2")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," TOREC_FONT_ARRAY "${TOREC_FONT_HEX}")
    string(APPEND TOREC_FONT_INC "static const unsigned char kFont${face}[] = {${TOREC_FONT_ARRAY}};\nstatic const unsigned long kFont${face}Size = ${TOREC_FONT_BYTES};\n")
endforeach()
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/gen/font_data.inc "${TOREC_FONT_INC}")

add_library(torecomp_overlay STATIC overlay.cpp theme.cpp strings.cpp ${TOREC_BACKEND_SOURCES})
add_library(torecomp::overlay ALIAS torecomp_overlay)
target_include_directories(torecomp_overlay
    PUBLIC ${PROJECT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/gen)
target_link_libraries(torecomp_overlay PUBLIC torecomp_overlay_core torecomp_sdl3 PRIVATE torecomp_imgui)
if(TOREC_OVERLAY_VULKAN)
    target_link_libraries(torecomp_overlay PUBLIC Vulkan::Vulkan)  # vulkan.h is part of the public headers
endif()
