#include "render_core/capabilities_probe.h"

#include <algorithm>
#include <sstream>

namespace render_core {

namespace {

std::string BoolString(bool value) {
    return value ? "1" : "0";
}

std::string VkVersionToString(uint32_t version) {
    std::ostringstream oss;
    oss << VK_VERSION_MAJOR(version) << "." << VK_VERSION_MINOR(version) << "."
        << VK_VERSION_PATCH(version);
    return oss.str();
}

std::string QueueFlagsToString(VkQueueFlags flags) {
    std::string result;
    if (flags & VK_QUEUE_GRAPHICS_BIT) {
        result += "GRAPHICS|";
    }
    if (flags & VK_QUEUE_COMPUTE_BIT) {
        result += "COMPUTE|";
    }
    if (flags & VK_QUEUE_TRANSFER_BIT) {
        result += "TRANSFER|";
    }
    if (flags & VK_QUEUE_SPARSE_BINDING_BIT) {
        result += "SPARSE|";
    }
    if (result.empty()) {
        return "NONE";
    }
    if (result.back() == '|') {
        result.pop_back();
    }
    return result;
}

const char* PresentModeToString(VkPresentModeKHR mode) {
    switch (mode) {
        case VK_PRESENT_MODE_IMMEDIATE_KHR:
            return "IMMEDIATE";
        case VK_PRESENT_MODE_MAILBOX_KHR:
            return "MAILBOX";
        case VK_PRESENT_MODE_FIFO_KHR:
            return "FIFO";
        case VK_PRESENT_MODE_FIFO_RELAXED_KHR:
            return "FIFO_RELAXED";
        default:
            return "UNKNOWN";
    }
}

const char* ColorSpaceToString(VkColorSpaceKHR colorSpace) {
    switch (colorSpace) {
        case VK_COLOR_SPACE_SRGB_NONLINEAR_KHR:
            return "SRGB_NONLINEAR";
        default:
            return "UNKNOWN";
    }
}

const char* DeviceTypeToString(VkPhysicalDeviceType type) {
    switch (type) {
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
            return "INTEGRATED_GPU";
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
            return "DISCRETE_GPU";
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
            return "VIRTUAL_GPU";
        case VK_PHYSICAL_DEVICE_TYPE_CPU:
            return "CPU";
        case VK_PHYSICAL_DEVICE_TYPE_OTHER:
        default:
            return "OTHER";
    }
}

const char* FormatToString(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R16G16B16A16_SFLOAT:
            return "R16G16B16A16_SFLOAT";
        case VK_FORMAT_B10G11R11_UFLOAT_PACK32:
            return "B10G11R11_UFLOAT_PACK32";
        case VK_FORMAT_R8G8B8A8_UNORM:
            return "R8G8B8A8_UNORM";
        case VK_FORMAT_B8G8R8A8_UNORM:
            return "B8G8R8A8_UNORM";
        default:
            return "UNKNOWN";
    }
}

std::vector<VkFormat> BuildDefaultFormatCandidates() {
    return {
        VK_FORMAT_R16G16B16A16_SFLOAT,
        VK_FORMAT_B10G11R11_UFLOAT_PACK32,
        VK_FORMAT_R8G8B8A8_UNORM,
        VK_FORMAT_B8G8R8A8_UNORM,
    };
}

VkSurfaceFormatKHR ChooseSurfaceFormat(const std::vector<SurfaceFormatInfo>& formats) {
    for (const auto& format : formats) {
        if (format.format == VK_FORMAT_R8G8B8A8_UNORM &&
            format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            VkSurfaceFormatKHR chosen{};
            chosen.format = format.format;
            chosen.colorSpace = format.colorSpace;
            return chosen;
        }
    }

    VkSurfaceFormatKHR chosen{};
    if (!formats.empty()) {
        chosen.format = formats.front().format;
        chosen.colorSpace = formats.front().colorSpace;
    }
    return chosen;
}

VkPresentModeKHR ChoosePresentMode(const std::vector<PresentModeInfo>& modes) {
    for (const auto& mode : modes) {
        if (mode.mode == VK_PRESENT_MODE_MAILBOX_KHR) {
            return mode.mode;
        }
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

}  // namespace

CapabilitiesSnapshot ProbeCapabilities(
    VkPhysicalDevice physicalDevice,
    VkSurfaceKHR surface,
    const LogSink& logSink
) {
    CapabilitiesSnapshot snapshot;
    if (physicalDevice == VK_NULL_HANDLE) {
        if (logSink.IsEnabled()) {
            logSink.Error("VulkanCaps probe 失败：physicalDevice 为 null");
        }
        return snapshot;
    }

    vkGetPhysicalDeviceProperties(physicalDevice, &snapshot.properties);
    vkGetPhysicalDeviceFeatures(physicalDevice, &snapshot.features);
    snapshot.limits = snapshot.properties.limits;

    uint32_t queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &queueFamilyCount, nullptr);
    std::vector<VkQueueFamilyProperties> queueProps(queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &queueFamilyCount, queueProps.data());

    snapshot.queueFamilies.reserve(queueFamilyCount);
    for (uint32_t i = 0; i < queueFamilyCount; i++) {
        QueueFamilyInfo info;
        info.index = i;
        info.queueCount = queueProps[i].queueCount;
        info.queueFlags = queueProps[i].queueFlags;
        if (surface != VK_NULL_HANDLE) {
            VkBool32 presentSupport = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(physicalDevice, i, surface, &presentSupport);
            info.supportsPresent = (presentSupport == VK_TRUE);
        }
        snapshot.queueFamilies.push_back(info);
    }

    for (const auto& info : snapshot.queueFamilies) {
        bool hasGraphics = (info.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
        bool hasCompute = (info.queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;
        if (hasGraphics && hasCompute && info.supportsPresent) {
            snapshot.hasUnifiedQueue = true;
            snapshot.unifiedQueueFamilyIndex = static_cast<int32_t>(info.index);
            break;
        }
    }

    if (surface != VK_NULL_HANDLE) {
        snapshot.hasSurface = true;
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
            physicalDevice,
            surface,
            &snapshot.surfaceCapabilities
        );

        uint32_t formatCount = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice, surface, &formatCount, nullptr);
        std::vector<VkSurfaceFormatKHR> formats(formatCount);
        if (formatCount > 0) {
            vkGetPhysicalDeviceSurfaceFormatsKHR(
                physicalDevice,
                surface,
                &formatCount,
                formats.data()
            );
        }
        snapshot.surfaceFormats.reserve(formatCount);
        for (const auto& format : formats) {
            SurfaceFormatInfo info;
            info.format = format.format;
            info.colorSpace = format.colorSpace;
            snapshot.surfaceFormats.push_back(info);
        }

        uint32_t presentModeCount = 0;
        vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice, surface, &presentModeCount, nullptr);
        std::vector<VkPresentModeKHR> presentModes(presentModeCount);
        if (presentModeCount > 0) {
            vkGetPhysicalDeviceSurfacePresentModesKHR(
                physicalDevice,
                surface,
                &presentModeCount,
                presentModes.data()
            );
        }
        snapshot.presentModes.reserve(presentModeCount);
        for (const auto& mode : presentModes) {
            PresentModeInfo info;
            info.mode = mode;
            snapshot.presentModes.push_back(info);
        }

        snapshot.suggestedSurfaceFormat = ChooseSurfaceFormat(snapshot.surfaceFormats);
        snapshot.suggestedPresentMode = ChoosePresentMode(snapshot.presentModes);
    }

    const auto candidates = BuildDefaultFormatCandidates();
    snapshot.formatSupports.reserve(candidates.size());
    for (const auto& format : candidates) {
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(physicalDevice, format, &properties);

        bool supportsColor =
            (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) != 0;
        bool supportsSampled =
            (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0;

        FormatSupportInfo info;
        info.format = format;
        info.supportsColorAttachment = supportsColor;
        info.supportsSampledImage = supportsSampled;
        snapshot.formatSupports.push_back(info);
    }

    snapshot.supportsLocalSizeX256 =
        snapshot.limits.maxComputeWorkGroupSize[0] >= 256 &&
        snapshot.limits.maxComputeWorkGroupInvocations >= 256;

    if (logSink.IsEnabled()) {
        EmitCapabilitiesLog(snapshot, logSink);
    }

    return snapshot;
}

void EmitCapabilitiesLog(const CapabilitiesSnapshot& snapshot, const LogSink& logSink) {
    if (!logSink.IsEnabled()) {
        return;
    }

    logSink.Info("VulkanCaps begin");

    logSink.Info("caps.deviceName=" + std::string(snapshot.properties.deviceName));
    logSink.Info("caps.vendorID=" + std::to_string(snapshot.properties.vendorID));
    logSink.Info("caps.deviceID=" + std::to_string(snapshot.properties.deviceID));
    logSink.Info("caps.deviceType=" + std::string(DeviceTypeToString(snapshot.properties.deviceType)));
    logSink.Info("caps.apiVersion=" + std::to_string(snapshot.properties.apiVersion));
    logSink.Info("caps.apiVersionReadable=" + VkVersionToString(snapshot.properties.apiVersion));
    logSink.Info("caps.driverVersion=" + std::to_string(snapshot.properties.driverVersion));

    logSink.Info("caps.queueFamilyCount=" + std::to_string(snapshot.queueFamilies.size()));
    for (const auto& queue : snapshot.queueFamilies) {
        std::ostringstream oss;
        oss << "caps.queue[" << queue.index << "].queueCount=" << queue.queueCount
            << " flags=" << QueueFlagsToString(queue.queueFlags)
            << " supportsPresent=" << BoolString(queue.supportsPresent);
        logSink.Info(oss.str());
    }
    logSink.Info("caps.queue.unifiedGfxComputePresent=" + BoolString(snapshot.hasUnifiedQueue));
    logSink.Info("caps.queue.unifiedFamilyIndex=" + std::to_string(snapshot.unifiedQueueFamilyIndex));

    if (snapshot.hasSurface) {
        const auto& caps = snapshot.surfaceCapabilities;
        logSink.Info("caps.surface.minImageCount=" + std::to_string(caps.minImageCount));
        logSink.Info("caps.surface.maxImageCount=" + std::to_string(caps.maxImageCount));
        logSink.Info("caps.surface.currentExtent=" + std::to_string(caps.currentExtent.width) + "x" +
                     std::to_string(caps.currentExtent.height));
        logSink.Info("caps.surface.supportedUsageFlags=" + std::to_string(caps.supportedUsageFlags));
        logSink.Info("caps.surface.supportedTransforms=" + std::to_string(caps.supportedTransforms));
        logSink.Info(
            "caps.surface.supportedCompositeAlpha=" + std::to_string(caps.supportedCompositeAlpha)
        );

        for (size_t i = 0; i < snapshot.surfaceFormats.size(); i++) {
            const auto& format = snapshot.surfaceFormats[i];
            std::ostringstream oss;
            oss << "caps.surface.format[" << i << "]=" << FormatToString(format.format)
                << " colorSpace=" << ColorSpaceToString(format.colorSpace);
            logSink.Info(oss.str());
        }

        for (size_t i = 0; i < snapshot.presentModes.size(); i++) {
            const auto& mode = snapshot.presentModes[i];
            std::ostringstream oss;
            oss << "caps.presentMode[" << i << "]=" << PresentModeToString(mode.mode);
            logSink.Info(oss.str());
        }

        logSink.Info(
            "caps.surface.selectedFormat=" + std::string(FormatToString(snapshot.suggestedSurfaceFormat.format))
        );
        logSink.Info(
            "caps.surface.selectedColorSpace=" + std::string(ColorSpaceToString(snapshot.suggestedSurfaceFormat.colorSpace))
        );
        logSink.Info(
            "caps.surface.selectedPresentMode=" + std::string(PresentModeToString(snapshot.suggestedPresentMode))
        );
    }

    logSink.Info("caps.limits.maxColorAttachments=" +
                 std::to_string(snapshot.limits.maxColorAttachments));
    logSink.Info("caps.limits.maxFragmentCombinedOutputResources=" +
                 std::to_string(snapshot.limits.maxFragmentCombinedOutputResources));

    logSink.Info("caps.limits.maxComputeWorkGroupInvocations=" +
                 std::to_string(snapshot.limits.maxComputeWorkGroupInvocations));
    logSink.Info("caps.limits.maxComputeWorkGroupSize=" +
                 std::to_string(snapshot.limits.maxComputeWorkGroupSize[0]) + "," +
                 std::to_string(snapshot.limits.maxComputeWorkGroupSize[1]) + "," +
                 std::to_string(snapshot.limits.maxComputeWorkGroupSize[2]));
    logSink.Info("caps.limits.maxComputeWorkGroupCount=" +
                 std::to_string(snapshot.limits.maxComputeWorkGroupCount[0]) + "," +
                 std::to_string(snapshot.limits.maxComputeWorkGroupCount[1]) + "," +
                 std::to_string(snapshot.limits.maxComputeWorkGroupCount[2]));
    logSink.Info("caps.compute.supportsLocalSizeX256=" + BoolString(snapshot.supportsLocalSizeX256));

    logSink.Info("caps.limits.maxStorageBufferRange=" +
                 std::to_string(snapshot.limits.maxStorageBufferRange));
    logSink.Info("caps.limits.maxPerStageDescriptorStorageBuffers=" +
                 std::to_string(snapshot.limits.maxPerStageDescriptorStorageBuffers));
    logSink.Info("caps.limits.maxDescriptorSetStorageBuffers=" +
                 std::to_string(snapshot.limits.maxDescriptorSetStorageBuffers));
    logSink.Info("caps.limits.maxBoundDescriptorSets=" +
                 std::to_string(snapshot.limits.maxBoundDescriptorSets));

    logSink.Info("caps.features.shaderStorageBufferArrayDynamicIndexing=" +
                 BoolString(snapshot.features.shaderStorageBufferArrayDynamicIndexing == VK_TRUE));
    logSink.Info("caps.features.vertexPipelineStoresAndAtomics=" +
                 BoolString(snapshot.features.vertexPipelineStoresAndAtomics == VK_TRUE));
    logSink.Info("caps.features.fragmentStoresAndAtomics=" +
                 BoolString(snapshot.features.fragmentStoresAndAtomics == VK_TRUE));

    for (const auto& formatSupport : snapshot.formatSupports) {
        std::ostringstream oss;
        oss << "caps.formatSupport." << FormatToString(formatSupport.format)
            << ".colorAttachment=" << BoolString(formatSupport.supportsColorAttachment)
            << " sampledImage=" << BoolString(formatSupport.supportsSampledImage);
        logSink.Info(oss.str());
    }

    logSink.Info("VulkanCaps end");
}

}  // namespace render_core
