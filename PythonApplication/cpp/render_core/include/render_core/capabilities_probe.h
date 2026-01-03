#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <vulkan/vulkan.h>

#include "render_core/log_sink.h"

namespace render_core {

/**
 * 队列族能力信息。
 */
struct QueueFamilyInfo {
    uint32_t index = 0;
    uint32_t queueCount = 0;
    VkQueueFlags queueFlags = 0;
    bool supportsPresent = false;
};

/**
 * Surface 格式信息。
 */
struct SurfaceFormatInfo {
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
};

/**
 * Present 模式信息。
 */
struct PresentModeInfo {
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
};

/**
 * 关键格式支持信息。
 */
struct FormatSupportInfo {
    VkFormat format = VK_FORMAT_UNDEFINED;
    bool supportsColorAttachment = false;
    bool supportsSampledImage = false;
};

/**
 * Vulkan 能力快照。
 */
struct CapabilitiesSnapshot {
    VkPhysicalDeviceProperties properties{};
    VkPhysicalDeviceFeatures features{};
    VkPhysicalDeviceLimits limits{};

    std::vector<QueueFamilyInfo> queueFamilies;

    bool hasSurface = false;
    VkSurfaceCapabilitiesKHR surfaceCapabilities{};
    std::vector<SurfaceFormatInfo> surfaceFormats;
    std::vector<PresentModeInfo> presentModes;

    std::vector<FormatSupportInfo> formatSupports;

    bool hasUnifiedQueue = false;
    int32_t unifiedQueueFamilyIndex = -1;
    bool supportsLocalSizeX256 = false;

    VkSurfaceFormatKHR suggestedSurfaceFormat{};
    VkPresentModeKHR suggestedPresentMode = VK_PRESENT_MODE_FIFO_KHR;
};

/**
 * 探测 Vulkan 能力并生成快照。
 */
CapabilitiesSnapshot ProbeCapabilities(
    VkPhysicalDevice physicalDevice,
    VkSurfaceKHR surface,
    const LogSink& logSink
);

/**
 * 输出能力摘要日志（扁平 key=value）。
 */
void EmitCapabilitiesLog(const CapabilitiesSnapshot& snapshot, const LogSink& logSink);

}  // namespace render_core
