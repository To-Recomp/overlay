# SPDX-License-Identifier: MIT
#
# torecomp_overlay_core: the manifest and the configuration files it describes. No window, no graphics.

find_package(nlohmann_json 3.11 QUIET)
if(NOT nlohmann_json_FOUND)
    include(FetchContent)
    set(JSON_BuildTests OFF CACHE INTERNAL "")
    set(JSON_Install OFF CACHE INTERNAL "")
    FetchContent_Declare(nlohmann_json
        GIT_REPOSITORY https://github.com/nlohmann/json.git
        GIT_TAG v3.11.3
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(nlohmann_json)
endif()

add_library(torecomp_overlay_core STATIC
    instance.cpp
    manifest.cpp
    number_format.cpp
    toml_edit.cpp)
add_library(torecomp::overlay_core ALIAS torecomp_overlay_core)
target_include_directories(torecomp_overlay_core PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(torecomp_overlay_core PRIVATE nlohmann_json::nlohmann_json)
target_compile_features(torecomp_overlay_core PUBLIC cxx_std_20)
