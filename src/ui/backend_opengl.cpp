// SPDX-License-Identifier: MIT
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>

#include "backend.h"
#include "torecomp/overlay/overlay.h"

namespace torecomp::overlay {
namespace {

class OpenGlBackend final : public detail::Backend {
public:
    bool init(SDL_Window* window, std::string& error) override {
        if (!ImGui_ImplSDL3_InitForOpenGL(window, SDL_GL_GetCurrentContext())) {
            error = "ImGui's SDL3 backend did not start";
            return false;
        }
        if (!ImGui_ImplOpenGL3_Init("#version 330 core")) {
            error = "ImGui's OpenGL 3 backend did not start (is an OpenGL 3.3 context current?)";
            ImGui_ImplSDL3_Shutdown();
            return false;
        }
        return true;
    }
    void new_frame() override { ImGui_ImplOpenGL3_NewFrame(); }
    void render(ImDrawData* data, const void*) override { ImGui_ImplOpenGL3_RenderDrawData(data); }
    void shutdown() override {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
    }
};

}  // namespace

std::unique_ptr<Overlay> Overlay::create(SDL_Window* window, const Options& options, std::string& error) {
    return create_with(window, options, std::make_unique<OpenGlBackend>(), error);
}

}  // namespace torecomp::overlay
