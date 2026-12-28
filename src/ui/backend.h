// SPDX-License-Identifier: MIT
//
// What differs between the renderers under Dear ImGui (backend_opengl.cpp, backend_vulkan.cpp).
#pragma once

#include <string>

struct ImDrawData;
struct SDL_Window;

namespace torecomp::overlay::detail {

class Backend {
public:
    virtual ~Backend() = default;
    // Starts ImGui's SDL3 and renderer backends on the current ImGui context; on failure nothing is left started.
    virtual bool init(SDL_Window* window, std::string& error) = 0;
    virtual void new_frame() = 0;
    virtual void render(ImDrawData* data, const void* frame) = 0;  // frame: what Overlay::draw_frame was given
    virtual void shutdown() = 0;                                   // both ImGui backends
};

}  // namespace torecomp::overlay::detail
