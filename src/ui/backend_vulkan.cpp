// SPDX-License-Identifier: MIT
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>

#include "backend.h"
#include "torecomp/overlay/vulkan.h"

namespace torecomp::overlay {
namespace {

class VulkanBackend final : public detail::Backend {
public:
    explicit VulkanBackend(const VulkanDevice& device) : device_(device) {}

    bool init(SDL_Window* window, std::string& error) override {
        if (!ImGui_ImplSDL3_InitForVulkan(window)) {
            error = "ImGui's SDL3 backend did not start";
            return false;
        }
        ImGui_ImplVulkan_InitInfo info{};
        info.ApiVersion = device_.api_version;
        info.Instance = device_.instance;
        info.PhysicalDevice = device_.physical_device;
        info.Device = device_.device;
        info.QueueFamily = device_.queue_family;
        info.Queue = device_.queue;
        info.DescriptorPoolSize = 16;  // the font atlas and its growth
        info.MinImageCount = 2;
        info.ImageCount = std::max(device_.image_count, 2u);
        info.UseDynamicRendering = true;
        VkPipelineRenderingCreateInfoKHR& rendering = info.PipelineInfoMain.PipelineRenderingCreateInfo;
        rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachmentFormats = &device_.color_format;
        if (!ImGui_ImplVulkan_Init(&info)) {
            error = "ImGui's Vulkan backend did not start";
            ImGui_ImplSDL3_Shutdown();
            return false;
        }
        return true;
    }
    void new_frame() override { ImGui_ImplVulkan_NewFrame(); }
    void render(ImDrawData* data, const void* frame) override {
        const auto& f = *static_cast<const VulkanFrame*>(frame);
        VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = f.view;
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
        info.renderArea.extent = f.extent;
        info.layerCount = 1;
        info.colorAttachmentCount = 1;
        info.pColorAttachments = &color;
        vkCmdBeginRendering(f.cmd, &info);
        ImGui_ImplVulkan_RenderDrawData(data, f.cmd);
        vkCmdEndRendering(f.cmd);
    }
    void shutdown() override {
        ImGui_ImplVulkan_Shutdown();
        ImGui_ImplSDL3_Shutdown();
    }

private:
    VulkanDevice device_;
};

}  // namespace

std::unique_ptr<Overlay> Overlay::create(SDL_Window* window, const VulkanDevice& device, const Options& options, std::string& error) {
    return create_with(window, options, std::make_unique<VulkanBackend>(device), error);
}

void Overlay::draw(const VulkanFrame& frame, double game_fps) {
    draw_frame(int(frame.extent.width), int(frame.extent.height), game_fps, &frame);
}

}  // namespace torecomp::overlay
