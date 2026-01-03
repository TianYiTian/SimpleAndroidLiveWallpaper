#pragma once

#include <vulkan/vulkan.h>

#include "render_core/log_sink.h"

namespace render_core {

/**
 * Render Core 运行时上下文。
 *
 * 由平台层创建并传入核心层，封装 Vulkan 设备句柄与共享配置。
 * 核心层仅使用这些句柄，不负责创建或销毁。
 */
struct RenderContext {
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkFormat selectedBloomFormat = VK_FORMAT_UNDEFINED;
    float rainRenderScale = 1.0f;
    LogSink logSink = CreateNullLogSink();
};

/**
 * Swapchain 相关信息。
 *
 * 用于资源与管线创建，由平台层在 swapchain 创建/重建时更新。
 */
struct SwapchainInfo {
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    VkRenderPass renderPass = VK_NULL_HANDLE;
};

}  // namespace render_core
