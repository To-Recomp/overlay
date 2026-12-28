// SPDX-License-Identifier: MIT
//
// The overlay over a Vulkan 1.3 renderer (dynamic rendering). The program keeps its swapchain and its command buffers;
// before presenting, with the swapchain image in VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, it calls
// Overlay::draw(frame, fps), then moves the image to the present layout. The overlay may submit its font uploads to
// `queue` (and wait for it) during draw, so draw comes from the thread that owns the queue. Destroy the overlay while
// the device is idle and before the device.
#pragma once

#include <vulkan/vulkan.h>

#include "torecomp/overlay/overlay.h"

namespace torecomp::overlay {

struct VulkanDevice {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical_device = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;  // created with the dynamicRendering feature
    uint32_t queue_family = 0;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t api_version = VK_API_VERSION_1_3;
    VkFormat color_format = VK_FORMAT_B8G8R8A8_UNORM;  // of the swapchain images
    uint32_t image_count = 3;                          // swapchain images (at least 2)
};

struct VulkanFrame {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;  // the image to be presented; its content is kept
    VkExtent2D extent{};
};

}  // namespace torecomp::overlay
