#pragma once

#include <string>

#include <vulkan/vulkan.h>

namespace render_core {

/**
 * Vulkan 结果码转字符串。
 *
 * 用于日志输出，覆盖常见的 VkResult 枚举值。
 */
std::string VkResultToString(VkResult result);

/**
 * Vulkan 格式转字符串。
 *
 * 用于日志输出，覆盖当前渲染流程使用的格式。
 */
const char* VkFormatToString(VkFormat format);

/**
 * 图像布局转换辅助函数。
 *
 * 在命令缓冲中插入图像内存屏障，完成布局转换。
 * 仅覆盖当前渲染流程使用的转换路径，非完整状态机。
 *
 * @param cmd 命令缓冲句柄
 * @param image 目标图像
 * @param oldLayout 旧布局
 * @param newLayout 新布局
 * @param aspectMask 图像方面掩码（COLOR/DEPTH）
 */
void TransitionImageLayout(
    VkCommandBuffer cmd,
    VkImage image,
    VkImageLayout oldLayout,
    VkImageLayout newLayout,
    VkImageAspectFlags aspectMask
);

}  // namespace render_core
