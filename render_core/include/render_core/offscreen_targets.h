#pragma once

#include <cstdint>

#include <vulkan/vulkan.h>

namespace render_core {

/**
 * Vulkan 离屏渲染目标。
 *
 * 封装单个离屏图像的完整资源：VkImage、VkDeviceMemory、VkImageView。
 */
struct OffscreenImage {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0;
    uint32_t height = 0;
};

/**
 * Vulkan 离屏目标集合。
 *
 * 包含多 Pass 渲染所需的全部离屏目标：
 * - color: 主颜色缓冲
 * - brightness: 亮度提取（Bloom 输入）
 * - blurA/blurB: 双缓冲模糊目标
 * - composite: 合成结果
 * - rain: 雨滴法线与遮罩（Post 折射用）
 * - depth: 深度缓冲
 */
struct OffscreenTargets {
    OffscreenImage color;
    OffscreenImage brightness;
    OffscreenImage blurA;
    OffscreenImage blurB;
    OffscreenImage composite;
    OffscreenImage rain;
    OffscreenImage depth;
};

}  // namespace render_core
