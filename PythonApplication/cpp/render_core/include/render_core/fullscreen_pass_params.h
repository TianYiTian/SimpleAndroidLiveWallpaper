#pragma once

#include <cstdint>

#include <vulkan/vulkan.h>

namespace render_core {

/**
 * 全屏 Pass 参数封装结构。
 * 用于统一全屏 Pass 的录制接口。
 */
struct FullscreenPassParams {
    VkImage targetImage = VK_NULL_HANDLE;    // 目标图像（VK_NULL_HANDLE 表示不需要 transition）
    VkImageLayout oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    const VkClearValue* clearValue = nullptr;
    uint32_t clearCount = 0;
    VkExtent2D extent{};  // 必须显式设置，{0,0} 会被视为无效
};

}  // namespace render_core
