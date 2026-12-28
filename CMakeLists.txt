cmake_minimum_required(VERSION 3.20)
project(torecomp_overlay VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# torecomp_overlay: the in-game settings overlay shared by every To-Recomp game, on every platform. Two libraries:
#   torecomp_overlay_core  the manifest (recomplauncher.json) and the configuration files it describes; no window, no
#                          graphics: what the launcher's settings screens do, in C++ (src/core)
#   torecomp_overlay       the Dear ImGui overlay drawn over the program's SDL3 window (src/ui), built from the core
option(TOREC_OVERLAY_UI "Build the overlay itself (Dear ImGui over SDL3); OFF builds only the core" ON)
option(TOREC_OVERLAY_OPENGL "The OpenGL 3 renderer" ON)
option(TOREC_OVERLAY_VULKAN "The Vulkan 1.3 renderer (include/torecomp/overlay/vulkan.h)" OFF)
option(TOREC_OVERLAY_TESTS "Build the unit tests" ON)

add_subdirectory(src/core)
if(TOREC_OVERLAY_UI)
    add_subdirectory(src/ui)
    if(TOREC_OVERLAY_OPENGL)
        add_subdirectory(tools/overlay_preview)
    endif()
endif()
if(TOREC_OVERLAY_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
