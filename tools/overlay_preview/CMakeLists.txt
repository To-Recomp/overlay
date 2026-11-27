# SPDX-License-Identifier: MIT
#
# Looks at the overlay without a game (a flat picture and the overlay over it). Not run by ctest.
add_executable(overlay_preview main.cpp)
target_link_libraries(overlay_preview PRIVATE torecomp_overlay)
