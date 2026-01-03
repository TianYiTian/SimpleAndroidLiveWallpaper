#include "render_core/vulkan_resources.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>

#include "render_core/fullscreen_shaders.h"
#include "render_core/vk_utils.h"

namespace render_core {

namespace {

constexpr uint32_t kPassDescriptorSetCount = 9;
constexpr float kMinRainRenderScale = 0.25f;

struct alignas(16) PassParams {
    float params0[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float params1[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float params2[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};

VkImageAspectFlags GetDepthAspectMask(VkFormat format) {
    switch (format) {
        case VK_FORMAT_D32_SFLOAT_S8_UINT:
        case VK_FORMAT_D24_UNORM_S8_UINT:
            return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        default:
            return VK_IMAGE_ASPECT_DEPTH_BIT;
    }
}

}  // namespace

bool VulkanResources::Initialize(const RenderContext& context, const SwapchainInfo& swapchainInfo) {
    destroyPassResources();
    destroyOffscreenTargets();

    physicalDevice_ = context.physicalDevice;
    device_ = context.device;
    selectedBloomFormat_ = context.selectedBloomFormat;
    logSink_ = context.logSink;
    rainRenderScale_ = std::clamp(context.rainRenderScale, kMinRainRenderScale, 1.0f);

    swapchainFormat_ = swapchainInfo.format;
    swapchainExtent_ = swapchainInfo.extent;
    renderPass_ = swapchainInfo.renderPass;

    if (device_ == VK_NULL_HANDLE || physicalDevice_ == VK_NULL_HANDLE) {
        logSink_.Error("VulkanResources 初始化失败：device/physicalDevice 无效");
        return false;
    }
    if (selectedBloomFormat_ == VK_FORMAT_UNDEFINED) {
        logSink_.Error("VulkanResources 初始化失败：bloom 格式未选择");
        return false;
    }

    if (!createOffscreenTargets()) {
        return false;
    }
    if (!createPassResources()) {
        destroyOffscreenTargets();
        return false;
    }

    logSink_.Info("VulkanResources 初始化完成");
    return true;
}

void VulkanResources::Destroy() {
    destroyPassResources();
    destroyOffscreenTargets();

    renderPass_ = VK_NULL_HANDLE;
    swapchainFormat_ = VK_FORMAT_UNDEFINED;
    swapchainExtent_ = {};
    selectedBloomFormat_ = VK_FORMAT_UNDEFINED;
    rainRenderScale_ = 1.0f;
    physicalDevice_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
}

const OffscreenTargets& VulkanResources::GetOffscreenTargets() const {
    return offscreenTargets_;
}

VkFormat VulkanResources::GetOffscreenColorFormat() const {
    return offscreenColorFormat_;
}

VkFormat VulkanResources::GetDepthFormat() const {
    return depthFormat_;
}

VkRenderPass VulkanResources::GetColorPassRenderPass() const {
    return colorPassRenderPass_;
}

VkRenderPass VulkanResources::GetBrightnessPassRenderPass() const {
    return brightnessPassRenderPass_;
}

VkRenderPass VulkanResources::GetBloomPassRenderPass() const {
    return bloomPassRenderPass_;
}

VkRenderPass VulkanResources::GetCompositePassRenderPass() const {
    return compositePassRenderPass_;
}

VkRenderPass VulkanResources::GetRainPassRenderPass() const {
    return rainPassRenderPass_;
}

VkFramebuffer VulkanResources::GetColorPassFramebuffer() const {
    return colorPassFramebuffer_;
}

VkFramebuffer VulkanResources::GetBrightnessFramebuffer() const {
    return brightnessFramebuffer_;
}

VkFramebuffer VulkanResources::GetBlurFramebufferA() const {
    return blurFramebufferA_;
}

VkFramebuffer VulkanResources::GetBlurFramebufferB() const {
    return blurFramebufferB_;
}

VkFramebuffer VulkanResources::GetCompositeFramebuffer() const {
    return compositeFramebuffer_;
}

VkFramebuffer VulkanResources::GetRainFramebuffer() const {
    return rainFramebuffer_;
}

VkImageView VulkanResources::GetRainImageView() const {
    return offscreenTargets_.rain.view;
}

VkDescriptorSetLayout VulkanResources::GetPassDescriptorSetLayout() const {
    return passDescriptorSetLayout_;
}

VkPipelineLayout VulkanResources::GetPassPipelineLayout() const {
    return passPipelineLayout_;
}

VkPipeline VulkanResources::GetBrightnessPipeline() const {
    return brightnessPipeline_;
}

VkPipeline VulkanResources::GetBlurPipeline() const {
    return blurPipeline_;
}

VkPipeline VulkanResources::GetCompositePipeline() const {
    return compositePipeline_;
}

VkPipeline VulkanResources::GetPostPipeline() const {
    return postPipeline_;
}

VkDescriptorSet VulkanResources::GetBrightnessDescriptorSet() const {
    return brightnessDescriptorSet_;
}

VkDescriptorSet VulkanResources::GetBlurHDescriptorSet() const {
    return blurHDescriptorSet_;
}

VkDescriptorSet VulkanResources::GetBlurVDescriptorSet() const {
    return blurVDescriptorSet_;
}

VkDescriptorSet VulkanResources::GetCompositeDescriptorSet() const {
    return compositeDescriptorSet_;
}

VkDescriptorSet VulkanResources::GetPostDescriptorSet() const {
    return postDescriptorSet_;
}

VkDescriptorSet VulkanResources::GetDebugColorDescriptorSet() const {
    return debugColorDescriptorSet_;
}

VkDescriptorSet VulkanResources::GetDebugBrightnessDescriptorSet() const {
    return debugBrightnessDescriptorSet_;
}

VkDescriptorSet VulkanResources::GetDebugBlurDescriptorSet() const {
    return debugBlurDescriptorSet_;
}

VkDescriptorSet VulkanResources::GetDebugCompositeDescriptorSet() const {
    return debugCompositeDescriptorSet_;
}

bool VulkanResources::createOffscreenTargets() {
    if (device_ == VK_NULL_HANDLE || physicalDevice_ == VK_NULL_HANDLE) {
        logSink_.Error("创建离屏目标失败：device/physicalDevice 无效");
        return false;
    }
    if (swapchainExtent_.width == 0 || swapchainExtent_.height == 0) {
        logSink_.Error("创建离屏目标失败：swapchain 尺寸无效");
        return false;
    }

    offscreenColorFormat_ = chooseColorFormat();
    if (offscreenColorFormat_ == VK_FORMAT_UNDEFINED) {
        logSink_.Error("创建离屏目标失败：找不到可用的颜色格式");
        return false;
    }

    depthFormat_ = chooseDepthFormat();
    if (depthFormat_ == VK_FORMAT_UNDEFINED) {
        logSink_.Error("创建离屏目标失败：找不到可用的深度格式");
        return false;
    }

    const VkFormat rainFormat = VK_FORMAT_R8G8B8A8_UNORM;
    VkFormatFeatureFlags rainFeatures = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    if (!supportsFormatFeatures(rainFormat, rainFeatures)) {
        logSink_.Error("创建离屏目标失败：rain 格式不支持所需特性");
        return false;
    }

    VkImageUsageFlags colorUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
        VK_IMAGE_USAGE_SAMPLED_BIT |
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkImageUsageFlags bloomUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
        VK_IMAGE_USAGE_SAMPLED_BIT |
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkImageUsageFlags rainUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
        VK_IMAGE_USAGE_SAMPLED_BIT |
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

    const uint32_t width = swapchainExtent_.width;
    const uint32_t height = swapchainExtent_.height;
    const uint32_t rainWidth = std::max(1u, static_cast<uint32_t>(width * rainRenderScale_));
    const uint32_t rainHeight = std::max(1u, static_cast<uint32_t>(height * rainRenderScale_));

    if (!createOffscreenImage(
            &offscreenTargets_.color,
            offscreenColorFormat_,
            colorUsage,
            VK_IMAGE_ASPECT_COLOR_BIT,
            width,
            height,
            "color")) {
        return false;
    }
    if (!createOffscreenImage(
            &offscreenTargets_.brightness,
            selectedBloomFormat_,
            bloomUsage,
            VK_IMAGE_ASPECT_COLOR_BIT,
            width,
            height,
            "brightness")) {
        return false;
    }
    if (!createOffscreenImage(
            &offscreenTargets_.blurA,
            selectedBloomFormat_,
            bloomUsage,
            VK_IMAGE_ASPECT_COLOR_BIT,
            width,
            height,
            "blurA")) {
        return false;
    }
    if (!createOffscreenImage(
            &offscreenTargets_.blurB,
            selectedBloomFormat_,
            bloomUsage,
            VK_IMAGE_ASPECT_COLOR_BIT,
            width,
            height,
            "blurB")) {
        return false;
    }
    if (!createOffscreenImage(
            &offscreenTargets_.composite,
            offscreenColorFormat_,
            colorUsage,
            VK_IMAGE_ASPECT_COLOR_BIT,
            width,
            height,
            "composite")) {
        return false;
    }
    if (!createOffscreenImage(
            &offscreenTargets_.rain,
            rainFormat,
            rainUsage,
            VK_IMAGE_ASPECT_COLOR_BIT,
            rainWidth,
            rainHeight,
            "rain")) {
        return false;
    }

    VkImageAspectFlags depthAspect = GetDepthAspectMask(depthFormat_);
    if (!createOffscreenImage(
            &offscreenTargets_.depth,
            depthFormat_,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
            depthAspect,
            width,
            height,
            "depth")) {
        return false;
    }

    std::string summary = std::string("offscreen 目标创建成功 color=") +
        VkFormatToString(offscreenColorFormat_) +
        " bloom=" + VkFormatToString(selectedBloomFormat_) +
        " rain=" + VkFormatToString(offscreenTargets_.rain.format) +
        " depth=" + VkFormatToString(depthFormat_) +
        " extent=" + std::to_string(width) + "x" + std::to_string(height) +
        " rainExtent=" + std::to_string(rainWidth) + "x" + std::to_string(rainHeight);
    logSink_.Info(summary);
    return true;
}

void VulkanResources::destroyOffscreenTargets() {
    destroyOffscreenImage(&offscreenTargets_.color);
    destroyOffscreenImage(&offscreenTargets_.brightness);
    destroyOffscreenImage(&offscreenTargets_.blurA);
    destroyOffscreenImage(&offscreenTargets_.blurB);
    destroyOffscreenImage(&offscreenTargets_.composite);
    destroyOffscreenImage(&offscreenTargets_.rain);
    destroyOffscreenImage(&offscreenTargets_.depth);
    offscreenColorFormat_ = VK_FORMAT_UNDEFINED;
    depthFormat_ = VK_FORMAT_UNDEFINED;
}

bool VulkanResources::createOffscreenImage(
    OffscreenImage* target,
    VkFormat format,
    VkImageUsageFlags usage,
    VkImageAspectFlags aspect,
    uint32_t width,
    uint32_t height,
    const char* label
) {
    if (target == nullptr) {
        return false;
    }

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent.width = width;
    imageInfo.extent.height = height;
    imageInfo.extent.depth = 1;
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.format = format;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = usage;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VkResult result = vkCreateImage(device_, &imageInfo, nullptr, &target->image);
    if (result != VK_SUCCESS) {
        logSink_.Error(std::string("vkCreateImage 失败(") + label + "): " + VkResultToString(result));
        return false;
    }

    VkMemoryRequirements memRequirements{};
    vkGetImageMemoryRequirements(device_, target->image, &memRequirements);

    uint32_t memoryType = findMemoryType(memRequirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memoryType == UINT32_MAX) {
        logSink_.Error(std::string("无法找到设备本地内存(") + label + ")");
        destroyOffscreenImage(target);
        return false;
    }

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memRequirements.size;
    allocInfo.memoryTypeIndex = memoryType;

    result = vkAllocateMemory(device_, &allocInfo, nullptr, &target->memory);
    if (result != VK_SUCCESS) {
        logSink_.Error(std::string("vkAllocateMemory 失败(") + label + "): " + VkResultToString(result));
        destroyOffscreenImage(target);
        return false;
    }

    result = vkBindImageMemory(device_, target->image, target->memory, 0);
    if (result != VK_SUCCESS) {
        logSink_.Error(std::string("vkBindImageMemory 失败(") + label + "): " + VkResultToString(result));
        destroyOffscreenImage(target);
        return false;
    }

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = target->image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = aspect;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;

    result = vkCreateImageView(device_, &viewInfo, nullptr, &target->view);
    if (result != VK_SUCCESS) {
        logSink_.Error(std::string("vkCreateImageView 失败(") + label + "): " + VkResultToString(result));
        destroyOffscreenImage(target);
        return false;
    }

    target->format = format;
    target->width = width;
    target->height = height;
    return true;
}

void VulkanResources::destroyOffscreenImage(OffscreenImage* target) {
    if (target == nullptr || device_ == VK_NULL_HANDLE) {
        return;
    }
    if (target->view != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, target->view, nullptr);
        target->view = VK_NULL_HANDLE;
    }
    if (target->image != VK_NULL_HANDLE) {
        vkDestroyImage(device_, target->image, nullptr);
        target->image = VK_NULL_HANDLE;
    }
    if (target->memory != VK_NULL_HANDLE) {
        vkFreeMemory(device_, target->memory, nullptr);
        target->memory = VK_NULL_HANDLE;
    }
    target->format = VK_FORMAT_UNDEFINED;
    target->width = 0;
    target->height = 0;
}

uint32_t VulkanResources::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) {
    VkPhysicalDeviceMemoryProperties memProperties{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memProperties);
    for (uint32_t i = 0; i < memProperties.memoryTypeCount; i++) {
        if ((typeFilter & (1u << i)) != 0 &&
            (memProperties.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    return UINT32_MAX;
}

bool VulkanResources::supportsFormatFeatures(VkFormat format, VkFormatFeatureFlags features) {
    VkFormatProperties props{};
    vkGetPhysicalDeviceFormatProperties(physicalDevice_, format, &props);
    return (props.optimalTilingFeatures & features) == features;
}

VkFormat VulkanResources::chooseColorFormat() {
    const VkFormat preferred = VK_FORMAT_R8G8B8A8_UNORM;
    VkFormatFeatureFlags features = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;

    if (supportsFormatFeatures(preferred, features)) {
        return preferred;
    }
    if (swapchainFormat_ != VK_FORMAT_UNDEFINED &&
        supportsFormatFeatures(swapchainFormat_, features)) {
        return swapchainFormat_;
    }
    if (selectedBloomFormat_ != VK_FORMAT_UNDEFINED &&
        supportsFormatFeatures(selectedBloomFormat_, features)) {
        return selectedBloomFormat_;
    }
    return VK_FORMAT_UNDEFINED;
}

VkFormat VulkanResources::chooseDepthFormat() {
    const std::array<VkFormat, 4> candidates = {
        VK_FORMAT_D32_SFLOAT,
        VK_FORMAT_D32_SFLOAT_S8_UINT,
        VK_FORMAT_D24_UNORM_S8_UINT,
        VK_FORMAT_D16_UNORM
    };

    for (VkFormat format : candidates) {
        if (supportsFormatFeatures(format, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) {
            return format;
        }
    }
    return VK_FORMAT_UNDEFINED;
}

bool VulkanResources::createRenderPasses() {
    if (device_ == VK_NULL_HANDLE) {
        return false;
    }
    if (offscreenColorFormat_ == VK_FORMAT_UNDEFINED || depthFormat_ == VK_FORMAT_UNDEFINED) {
        logSink_.Error("创建 RenderPass 失败：离屏格式未准备");
        return false;
    }
    if (selectedBloomFormat_ == VK_FORMAT_UNDEFINED) {
        logSink_.Error("创建 RenderPass 失败：bloom 格式无效");
        return false;
    }

    if (colorPassRenderPass_ != VK_NULL_HANDLE ||
        brightnessPassRenderPass_ != VK_NULL_HANDLE ||
        rainPassRenderPass_ != VK_NULL_HANDLE ||
        bloomPassRenderPass_ != VK_NULL_HANDLE ||
        compositePassRenderPass_ != VK_NULL_HANDLE) {
        destroyRenderPasses();
    }

    {
        VkAttachmentDescription colorAttachment{};
        colorAttachment.format = offscreenColorFormat_;
        colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAttachment.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorAttachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentDescription depthAttachment{};
        depthAttachment.format = depthFormat_;
        depthAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
        depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depthAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        depthAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depthAttachment.initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depthAttachment.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        std::array<VkAttachmentDescription, 2> attachments = {colorAttachment, depthAttachment};

        VkAttachmentReference colorRef{};
        colorRef.attachment = 0;
        colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkAttachmentReference depthRef{};
        depthRef.attachment = 1;
        depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorRef;
        subpass.pDepthStencilAttachment = &depthRef;

        std::array<VkSubpassDependency, 2> dependencies{};
        dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[0].dstSubpass = 0;
        dependencies[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dependencies[0].srcAccessMask = 0;
        dependencies[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

        dependencies[1].srcSubpass = 0;
        dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo renderPassInfo{};
        renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        renderPassInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
        renderPassInfo.pAttachments = attachments.data();
        renderPassInfo.subpassCount = 1;
        renderPassInfo.pSubpasses = &subpass;
        renderPassInfo.dependencyCount = static_cast<uint32_t>(dependencies.size());
        renderPassInfo.pDependencies = dependencies.data();

        VkResult result = vkCreateRenderPass(device_, &renderPassInfo, nullptr, &colorPassRenderPass_);
        if (result != VK_SUCCESS) {
            logSink_.Error("vkCreateRenderPass(color) 失败：" + VkResultToString(result));
            return false;
        }
    }

    {
        VkAttachmentDescription colorAttachment{};
        colorAttachment.format = selectedBloomFormat_;
        colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAttachment.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorAttachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentReference colorRef{};
        colorRef.attachment = 0;
        colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorRef;

        std::array<VkSubpassDependency, 2> dependencies{};
        dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[0].dstSubpass = 0;
        dependencies[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[0].srcAccessMask = 0;
        dependencies[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        dependencies[1].srcSubpass = 0;
        dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo renderPassInfo{};
        renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        renderPassInfo.attachmentCount = 1;
        renderPassInfo.pAttachments = &colorAttachment;
        renderPassInfo.subpassCount = 1;
        renderPassInfo.pSubpasses = &subpass;
        renderPassInfo.dependencyCount = static_cast<uint32_t>(dependencies.size());
        renderPassInfo.pDependencies = dependencies.data();

        VkResult result = vkCreateRenderPass(device_, &renderPassInfo, nullptr, &brightnessPassRenderPass_);
        if (result != VK_SUCCESS) {
            logSink_.Error("vkCreateRenderPass(brightness) 失败：" + VkResultToString(result));
            return false;
        }
    }

    {
        VkAttachmentDescription colorAttachment{};
        colorAttachment.format = offscreenTargets_.rain.format;
        colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAttachment.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorAttachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentReference colorRef{};
        colorRef.attachment = 0;
        colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorRef;

        std::array<VkSubpassDependency, 2> dependencies{};
        dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[0].dstSubpass = 0;
        dependencies[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[0].srcAccessMask = 0;
        dependencies[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        dependencies[1].srcSubpass = 0;
        dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo renderPassInfo{};
        renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        renderPassInfo.attachmentCount = 1;
        renderPassInfo.pAttachments = &colorAttachment;
        renderPassInfo.subpassCount = 1;
        renderPassInfo.pSubpasses = &subpass;
        renderPassInfo.dependencyCount = static_cast<uint32_t>(dependencies.size());
        renderPassInfo.pDependencies = dependencies.data();

        VkResult result = vkCreateRenderPass(device_, &renderPassInfo, nullptr, &rainPassRenderPass_);
        if (result != VK_SUCCESS) {
            logSink_.Error("vkCreateRenderPass(rain) 失败：" + VkResultToString(result));
            return false;
        }
    }

    {
        VkAttachmentDescription colorAttachment{};
        colorAttachment.format = selectedBloomFormat_;
        colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAttachment.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorAttachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentReference colorRef{};
        colorRef.attachment = 0;
        colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorRef;

        std::array<VkSubpassDependency, 2> dependencies{};
        dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[0].dstSubpass = 0;
        dependencies[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[0].srcAccessMask = 0;
        dependencies[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        dependencies[1].srcSubpass = 0;
        dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo renderPassInfo{};
        renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        renderPassInfo.attachmentCount = 1;
        renderPassInfo.pAttachments = &colorAttachment;
        renderPassInfo.subpassCount = 1;
        renderPassInfo.pSubpasses = &subpass;
        renderPassInfo.dependencyCount = static_cast<uint32_t>(dependencies.size());
        renderPassInfo.pDependencies = dependencies.data();

        VkResult result = vkCreateRenderPass(device_, &renderPassInfo, nullptr, &bloomPassRenderPass_);
        if (result != VK_SUCCESS) {
            logSink_.Error("vkCreateRenderPass(bloom) 失败：" + VkResultToString(result));
            return false;
        }
    }

    {
        VkAttachmentDescription colorAttachment{};
        colorAttachment.format = offscreenColorFormat_;
        colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAttachment.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorAttachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentReference colorRef{};
        colorRef.attachment = 0;
        colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorRef;

        std::array<VkSubpassDependency, 2> dependencies{};
        dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[0].dstSubpass = 0;
        dependencies[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[0].srcAccessMask = 0;
        dependencies[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        dependencies[1].srcSubpass = 0;
        dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo renderPassInfo{};
        renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        renderPassInfo.attachmentCount = 1;
        renderPassInfo.pAttachments = &colorAttachment;
        renderPassInfo.subpassCount = 1;
        renderPassInfo.pSubpasses = &subpass;
        renderPassInfo.dependencyCount = static_cast<uint32_t>(dependencies.size());
        renderPassInfo.pDependencies = dependencies.data();

        VkResult result = vkCreateRenderPass(device_, &renderPassInfo, nullptr, &compositePassRenderPass_);
        if (result != VK_SUCCESS) {
            logSink_.Error("vkCreateRenderPass(composite) 失败：" + VkResultToString(result));
            return false;
        }
    }

    return true;
}

void VulkanResources::destroyRenderPasses() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    if (colorPassRenderPass_ != VK_NULL_HANDLE) {
        vkDestroyRenderPass(device_, colorPassRenderPass_, nullptr);
        colorPassRenderPass_ = VK_NULL_HANDLE;
    }
    if (brightnessPassRenderPass_ != VK_NULL_HANDLE) {
        vkDestroyRenderPass(device_, brightnessPassRenderPass_, nullptr);
        brightnessPassRenderPass_ = VK_NULL_HANDLE;
    }
    if (rainPassRenderPass_ != VK_NULL_HANDLE) {
        vkDestroyRenderPass(device_, rainPassRenderPass_, nullptr);
        rainPassRenderPass_ = VK_NULL_HANDLE;
    }
    if (bloomPassRenderPass_ != VK_NULL_HANDLE) {
        vkDestroyRenderPass(device_, bloomPassRenderPass_, nullptr);
        bloomPassRenderPass_ = VK_NULL_HANDLE;
    }
    if (compositePassRenderPass_ != VK_NULL_HANDLE) {
        vkDestroyRenderPass(device_, compositePassRenderPass_, nullptr);
        compositePassRenderPass_ = VK_NULL_HANDLE;
    }
}

bool VulkanResources::createFramebuffers() {
    if (device_ == VK_NULL_HANDLE) {
        return false;
    }
    if (colorPassRenderPass_ == VK_NULL_HANDLE ||
        brightnessPassRenderPass_ == VK_NULL_HANDLE ||
        rainPassRenderPass_ == VK_NULL_HANDLE ||
        bloomPassRenderPass_ == VK_NULL_HANDLE ||
        compositePassRenderPass_ == VK_NULL_HANDLE) {
        return false;
    }

    if (offscreenTargets_.color.view == VK_NULL_HANDLE ||
        offscreenTargets_.brightness.view == VK_NULL_HANDLE ||
        offscreenTargets_.blurA.view == VK_NULL_HANDLE ||
        offscreenTargets_.blurB.view == VK_NULL_HANDLE ||
        offscreenTargets_.composite.view == VK_NULL_HANDLE ||
        offscreenTargets_.rain.view == VK_NULL_HANDLE ||
        offscreenTargets_.depth.view == VK_NULL_HANDLE) {
        logSink_.Error("创建 Framebuffer 失败：离屏纹理未就绪");
        return false;
    }

    VkExtent2D extent{};
    extent.width = offscreenTargets_.color.width;
    extent.height = offscreenTargets_.color.height;
    VkExtent2D rainExtent{};
    rainExtent.width = offscreenTargets_.rain.width;
    rainExtent.height = offscreenTargets_.rain.height;

    {
        VkImageView attachments[] = {offscreenTargets_.color.view, offscreenTargets_.depth.view};
        VkFramebufferCreateInfo framebufferInfo{};
        framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebufferInfo.renderPass = colorPassRenderPass_;
        framebufferInfo.attachmentCount = 2;
        framebufferInfo.pAttachments = attachments;
        framebufferInfo.width = extent.width;
        framebufferInfo.height = extent.height;
        framebufferInfo.layers = 1;

        VkResult result = vkCreateFramebuffer(device_, &framebufferInfo, nullptr, &colorPassFramebuffer_);
        if (result != VK_SUCCESS) {
            logSink_.Error("vkCreateFramebuffer(color) 失败：" + VkResultToString(result));
            return false;
        }
    }

    {
        VkImageView attachments[] = {offscreenTargets_.brightness.view};
        VkFramebufferCreateInfo framebufferInfo{};
        framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebufferInfo.renderPass = brightnessPassRenderPass_;
        framebufferInfo.attachmentCount = 1;
        framebufferInfo.pAttachments = attachments;
        framebufferInfo.width = extent.width;
        framebufferInfo.height = extent.height;
        framebufferInfo.layers = 1;

        VkResult result = vkCreateFramebuffer(device_, &framebufferInfo, nullptr, &brightnessFramebuffer_);
        if (result != VK_SUCCESS) {
            logSink_.Error("vkCreateFramebuffer(brightness) 失败：" + VkResultToString(result));
            return false;
        }
    }

    {
        VkImageView attachments[] = {offscreenTargets_.rain.view};
        VkFramebufferCreateInfo framebufferInfo{};
        framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebufferInfo.renderPass = rainPassRenderPass_;
        framebufferInfo.attachmentCount = 1;
        framebufferInfo.pAttachments = attachments;
        framebufferInfo.width = rainExtent.width;
        framebufferInfo.height = rainExtent.height;
        framebufferInfo.layers = 1;

        VkResult result = vkCreateFramebuffer(device_, &framebufferInfo, nullptr, &rainFramebuffer_);
        if (result != VK_SUCCESS) {
            logSink_.Error("vkCreateFramebuffer(rain) 失败：" + VkResultToString(result));
            return false;
        }
    }

    {
        VkImageView attachments[] = {offscreenTargets_.blurA.view};
        VkFramebufferCreateInfo framebufferInfo{};
        framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebufferInfo.renderPass = bloomPassRenderPass_;
        framebufferInfo.attachmentCount = 1;
        framebufferInfo.pAttachments = attachments;
        framebufferInfo.width = extent.width;
        framebufferInfo.height = extent.height;
        framebufferInfo.layers = 1;

        VkResult result = vkCreateFramebuffer(device_, &framebufferInfo, nullptr, &blurFramebufferA_);
        if (result != VK_SUCCESS) {
            logSink_.Error("vkCreateFramebuffer(blurA) 失败：" + VkResultToString(result));
            return false;
        }
    }

    {
        VkImageView attachments[] = {offscreenTargets_.blurB.view};
        VkFramebufferCreateInfo framebufferInfo{};
        framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebufferInfo.renderPass = bloomPassRenderPass_;
        framebufferInfo.attachmentCount = 1;
        framebufferInfo.pAttachments = attachments;
        framebufferInfo.width = extent.width;
        framebufferInfo.height = extent.height;
        framebufferInfo.layers = 1;

        VkResult result = vkCreateFramebuffer(device_, &framebufferInfo, nullptr, &blurFramebufferB_);
        if (result != VK_SUCCESS) {
            logSink_.Error("vkCreateFramebuffer(blurB) 失败：" + VkResultToString(result));
            return false;
        }
    }

    {
        VkImageView attachments[] = {offscreenTargets_.composite.view};
        VkFramebufferCreateInfo framebufferInfo{};
        framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebufferInfo.renderPass = compositePassRenderPass_;
        framebufferInfo.attachmentCount = 1;
        framebufferInfo.pAttachments = attachments;
        framebufferInfo.width = extent.width;
        framebufferInfo.height = extent.height;
        framebufferInfo.layers = 1;

        VkResult result = vkCreateFramebuffer(device_, &framebufferInfo, nullptr, &compositeFramebuffer_);
        if (result != VK_SUCCESS) {
            logSink_.Error("vkCreateFramebuffer(composite) 失败：" + VkResultToString(result));
            return false;
        }
    }

    return true;
}

void VulkanResources::destroyFramebuffers() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    if (colorPassFramebuffer_ != VK_NULL_HANDLE) {
        vkDestroyFramebuffer(device_, colorPassFramebuffer_, nullptr);
        colorPassFramebuffer_ = VK_NULL_HANDLE;
    }
    if (brightnessFramebuffer_ != VK_NULL_HANDLE) {
        vkDestroyFramebuffer(device_, brightnessFramebuffer_, nullptr);
        brightnessFramebuffer_ = VK_NULL_HANDLE;
    }
    if (rainFramebuffer_ != VK_NULL_HANDLE) {
        vkDestroyFramebuffer(device_, rainFramebuffer_, nullptr);
        rainFramebuffer_ = VK_NULL_HANDLE;
    }
    if (blurFramebufferA_ != VK_NULL_HANDLE) {
        vkDestroyFramebuffer(device_, blurFramebufferA_, nullptr);
        blurFramebufferA_ = VK_NULL_HANDLE;
    }
    if (blurFramebufferB_ != VK_NULL_HANDLE) {
        vkDestroyFramebuffer(device_, blurFramebufferB_, nullptr);
        blurFramebufferB_ = VK_NULL_HANDLE;
    }
    if (compositeFramebuffer_ != VK_NULL_HANDLE) {
        vkDestroyFramebuffer(device_, compositeFramebuffer_, nullptr);
        compositeFramebuffer_ = VK_NULL_HANDLE;
    }
}

bool VulkanResources::createDescriptorResources() {
    if (!createSampler()) {
        return false;
    }
    if (!createDescriptorPool()) {
        return false;
    }
    if (!allocateDescriptorSets()) {
        return false;
    }

    VkDeviceSize bufferSize = sizeof(PassParams);
    if (!createUniformBuffer(bufferSize, &brightnessUniformBuffer_, &brightnessUniformMemory_) ||
        !createUniformBuffer(bufferSize, &blurHUniformBuffer_, &blurHUniformMemory_) ||
        !createUniformBuffer(bufferSize, &blurVUniformBuffer_, &blurVUniformMemory_) ||
        !createUniformBuffer(bufferSize, &compositeUniformBuffer_, &compositeUniformMemory_) ||
        !createUniformBuffer(bufferSize, &postUniformBuffer_, &postUniformMemory_) ||
        !createUniformBuffer(bufferSize, &debugUniformBuffer_, &debugUniformMemory_)) {
        logSink_.Error("创建 UniformBuffer 失败");
        return false;
    }

    auto writeUniform = [&](VkDeviceMemory memory, const PassParams& params) -> bool {
        void* data = nullptr;
        VkResult mapResult = vkMapMemory(device_, memory, 0, sizeof(PassParams), 0, &data);
        if (mapResult != VK_SUCCESS || data == nullptr) {
            logSink_.Error("vkMapMemory 失败：" + VkResultToString(mapResult));
            return false;
        }
        std::memcpy(data, &params, sizeof(PassParams));
        vkUnmapMemory(device_, memory);
        return true;
    };

    PassParams brightnessParams{};
    brightnessParams.params0[0] = 0.3f;
    if (!writeUniform(brightnessUniformMemory_, brightnessParams)) {
        return false;
    }

    PassParams blurHParams{};
    blurHParams.params1[0] = 1.0f;
    if (!writeUniform(blurHUniformMemory_, blurHParams)) {
        return false;
    }

    PassParams blurVParams{};
    blurVParams.params1[1] = 1.0f;
    if (!writeUniform(blurVUniformMemory_, blurVParams)) {
        return false;
    }

    PassParams compositeParams{};
    compositeParams.params0[1] = 1.0f;
    if (!writeUniform(compositeUniformMemory_, compositeParams)) {
        return false;
    }

    PassParams postParams{};
    postParams.params0[1] = 1.0f;
    postParams.params0[2] = 2.5f;
    postParams.params1[2] = static_cast<float>(swapchainExtent_.width);
    postParams.params1[3] = static_cast<float>(swapchainExtent_.height);
    postParams.params2[0] = 1.0f;  // hasRain = true（rain target 始终可用）
    if (!writeUniform(postUniformMemory_, postParams)) {
        return false;
    }

    PassParams debugParams{};
    debugParams.params0[1] = 0.0f;
    debugParams.params0[2] = 0.0f;
    debugParams.params1[2] = static_cast<float>(swapchainExtent_.width);
    debugParams.params1[3] = static_cast<float>(swapchainExtent_.height);
    debugParams.params2[0] = 0.0f;
    if (!writeUniform(debugUniformMemory_, debugParams)) {
        return false;
    }

    if (!updateDescriptorSet(
            brightnessDescriptorSet_,
            offscreenTargets_.color.view,
            offscreenTargets_.color.view,
            offscreenTargets_.color.view,
            brightnessUniformBuffer_)) {
        return false;
    }
    if (!updateDescriptorSet(
            blurHDescriptorSet_,
            offscreenTargets_.brightness.view,
            offscreenTargets_.brightness.view,
            offscreenTargets_.brightness.view,
            blurHUniformBuffer_)) {
        return false;
    }
    if (!updateDescriptorSet(
            blurVDescriptorSet_,
            offscreenTargets_.blurA.view,
            offscreenTargets_.blurA.view,
            offscreenTargets_.blurA.view,
            blurVUniformBuffer_)) {
        return false;
    }
    if (!updateDescriptorSet(
            compositeDescriptorSet_,
            offscreenTargets_.color.view,
            offscreenTargets_.blurB.view,
            offscreenTargets_.color.view,
            compositeUniformBuffer_)) {
        return false;
    }
    if (!updateDescriptorSet(
            postDescriptorSet_,
            offscreenTargets_.composite.view,
            offscreenTargets_.blurB.view,
            offscreenTargets_.rain.view,
            postUniformBuffer_)) {
        return false;
    }
    if (!updateDescriptorSet(
            debugColorDescriptorSet_,
            offscreenTargets_.color.view,
            offscreenTargets_.color.view,
            offscreenTargets_.color.view,
            debugUniformBuffer_)) {
        return false;
    }
    if (!updateDescriptorSet(
            debugBrightnessDescriptorSet_,
            offscreenTargets_.brightness.view,
            offscreenTargets_.brightness.view,
            offscreenTargets_.brightness.view,
            debugUniformBuffer_)) {
        return false;
    }
    if (!updateDescriptorSet(
            debugBlurDescriptorSet_,
            offscreenTargets_.blurB.view,
            offscreenTargets_.blurB.view,
            offscreenTargets_.blurB.view,
            debugUniformBuffer_)) {
        return false;
    }
    if (!updateDescriptorSet(
            debugCompositeDescriptorSet_,
            offscreenTargets_.composite.view,
            offscreenTargets_.composite.view,
            offscreenTargets_.composite.view,
            debugUniformBuffer_)) {
        return false;
    }

    return true;
}

void VulkanResources::destroyDescriptorResources() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }

    auto destroyUniform = [&](VkBuffer& buffer, VkDeviceMemory& memory) {
        if (buffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(device_, buffer, nullptr);
            buffer = VK_NULL_HANDLE;
        }
        if (memory != VK_NULL_HANDLE) {
            vkFreeMemory(device_, memory, nullptr);
            memory = VK_NULL_HANDLE;
        }
    };

    destroyUniform(brightnessUniformBuffer_, brightnessUniformMemory_);
    destroyUniform(blurHUniformBuffer_, blurHUniformMemory_);
    destroyUniform(blurVUniformBuffer_, blurVUniformMemory_);
    destroyUniform(compositeUniformBuffer_, compositeUniformMemory_);
    destroyUniform(postUniformBuffer_, postUniformMemory_);
    destroyUniform(debugUniformBuffer_, debugUniformMemory_);

    if (descriptorPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
        descriptorPool_ = VK_NULL_HANDLE;
    }

    brightnessDescriptorSet_ = VK_NULL_HANDLE;
    blurHDescriptorSet_ = VK_NULL_HANDLE;
    blurVDescriptorSet_ = VK_NULL_HANDLE;
    compositeDescriptorSet_ = VK_NULL_HANDLE;
    postDescriptorSet_ = VK_NULL_HANDLE;
    debugColorDescriptorSet_ = VK_NULL_HANDLE;
    debugBrightnessDescriptorSet_ = VK_NULL_HANDLE;
    debugBlurDescriptorSet_ = VK_NULL_HANDLE;
    debugCompositeDescriptorSet_ = VK_NULL_HANDLE;

    if (sampler_ != VK_NULL_HANDLE) {
        vkDestroySampler(device_, sampler_, nullptr);
        sampler_ = VK_NULL_HANDLE;
    }
}

bool VulkanResources::createSampler() {
    if (sampler_ != VK_NULL_HANDLE) {
        return true;
    }

    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.anisotropyEnable = VK_FALSE;
    samplerInfo.maxAnisotropy = 1.0f;
    samplerInfo.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    samplerInfo.unnormalizedCoordinates = VK_FALSE;
    samplerInfo.compareEnable = VK_FALSE;
    samplerInfo.compareOp = VK_COMPARE_OP_ALWAYS;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;

    VkResult result = vkCreateSampler(device_, &samplerInfo, nullptr, &sampler_);
    if (result != VK_SUCCESS) {
        logSink_.Error("vkCreateSampler 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool VulkanResources::createDescriptorPool() {
    if (descriptorPool_ != VK_NULL_HANDLE) {
        return true;
    }

    std::array<VkDescriptorPoolSize, 2> poolSizes{};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[0].descriptorCount = kPassDescriptorSetCount * 3;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    poolSizes[1].descriptorCount = kPassDescriptorSetCount;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();
    poolInfo.maxSets = kPassDescriptorSetCount;

    VkResult result = vkCreateDescriptorPool(device_, &poolInfo, nullptr, &descriptorPool_);
    if (result != VK_SUCCESS) {
        logSink_.Error("vkCreateDescriptorPool 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool VulkanResources::allocateDescriptorSets() {
    if (descriptorPool_ == VK_NULL_HANDLE || passDescriptorSetLayout_ == VK_NULL_HANDLE) {
        return false;
    }

    std::array<VkDescriptorSetLayout, kPassDescriptorSetCount> layouts{};
    layouts.fill(passDescriptorSetLayout_);

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descriptorPool_;
    allocInfo.descriptorSetCount = kPassDescriptorSetCount;
    allocInfo.pSetLayouts = layouts.data();

    std::array<VkDescriptorSet, kPassDescriptorSetCount> sets{};
    VkResult result = vkAllocateDescriptorSets(device_, &allocInfo, sets.data());
    if (result != VK_SUCCESS) {
        logSink_.Error("vkAllocateDescriptorSets 失败：" + VkResultToString(result));
        return false;
    }

    brightnessDescriptorSet_ = sets[0];
    blurHDescriptorSet_ = sets[1];
    blurVDescriptorSet_ = sets[2];
    compositeDescriptorSet_ = sets[3];
    postDescriptorSet_ = sets[4];
    debugColorDescriptorSet_ = sets[5];
    debugBrightnessDescriptorSet_ = sets[6];
    debugBlurDescriptorSet_ = sets[7];
    debugCompositeDescriptorSet_ = sets[8];
    return true;
}

bool VulkanResources::createUniformBuffer(VkDeviceSize size, VkBuffer* buffer, VkDeviceMemory* memory) {
    if (device_ == VK_NULL_HANDLE || buffer == nullptr || memory == nullptr) {
        return false;
    }

    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = size;
    bufferInfo.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VkResult result = vkCreateBuffer(device_, &bufferInfo, nullptr, buffer);
    if (result != VK_SUCCESS) {
        logSink_.Error("vkCreateBuffer 失败：" + VkResultToString(result));
        return false;
    }

    VkMemoryRequirements memRequirements{};
    vkGetBufferMemoryRequirements(device_, *buffer, &memRequirements);

    uint32_t memoryType = findMemoryType(
        memRequirements.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
    );
    if (memoryType == UINT32_MAX) {
        logSink_.Error("无法找到 host 可见内存");
        return false;
    }

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memRequirements.size;
    allocInfo.memoryTypeIndex = memoryType;

    result = vkAllocateMemory(device_, &allocInfo, nullptr, memory);
    if (result != VK_SUCCESS) {
        logSink_.Error("vkAllocateMemory(uniform) 失败：" + VkResultToString(result));
        return false;
    }

    result = vkBindBufferMemory(device_, *buffer, *memory, 0);
    if (result != VK_SUCCESS) {
        logSink_.Error("vkBindBufferMemory(uniform) 失败：" + VkResultToString(result));
        return false;
    }

    return true;
}

bool VulkanResources::updateDescriptorSet(
    VkDescriptorSet descriptorSet,
    VkImageView texture0,
    VkImageView texture1,
    VkImageView texture2,
    VkBuffer uniformBuffer
) {
    if (descriptorSet == VK_NULL_HANDLE || sampler_ == VK_NULL_HANDLE || uniformBuffer == VK_NULL_HANDLE) {
        return false;
    }
    if (texture0 == VK_NULL_HANDLE || texture1 == VK_NULL_HANDLE || texture2 == VK_NULL_HANDLE) {
        logSink_.Error("更新 DescriptorSet 失败：纹理视图无效");
        return false;
    }

    std::array<VkDescriptorImageInfo, 3> imageInfos{};
    imageInfos[0].sampler = sampler_;
    imageInfos[0].imageView = texture0;
    imageInfos[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    imageInfos[1].sampler = sampler_;
    imageInfos[1].imageView = texture1;
    imageInfos[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    imageInfos[2].sampler = sampler_;
    imageInfos[2].imageView = texture2;
    imageInfos[2].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkDescriptorBufferInfo bufferInfo{};
    bufferInfo.buffer = uniformBuffer;
    bufferInfo.offset = 0;
    bufferInfo.range = sizeof(PassParams);

    std::array<VkWriteDescriptorSet, 4> writes{};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = descriptorSet;
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].pImageInfo = &imageInfos[0];

    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet = descriptorSet;
    writes[1].dstBinding = 1;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].pImageInfo = &imageInfos[1];

    writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[2].dstSet = descriptorSet;
    writes[2].dstBinding = 2;
    writes[2].descriptorCount = 1;
    writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[2].pImageInfo = &imageInfos[2];

    writes[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[3].dstSet = descriptorSet;
    writes[3].dstBinding = 3;
    writes[3].descriptorCount = 1;
    writes[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    writes[3].pBufferInfo = &bufferInfo;

    vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
    return true;
}

bool VulkanResources::createPassResources() {
    if (!createRenderPasses()) {
        destroyPassResources();
        return false;
    }
    if (!createFramebuffers()) {
        destroyPassResources();
        return false;
    }
    if (!createPassDescriptorSetLayout()) {
        destroyPassResources();
        return false;
    }
    if (!createPassPipelineLayout()) {
        destroyPassResources();
        return false;
    }
    if (!createShaderModules()) {
        destroyPassResources();
        return false;
    }
    if (!createPassPipelines()) {
        destroyPassResources();
        return false;
    }
    if (!createDescriptorResources()) {
        destroyPassResources();
        return false;
    }
    logSink_.Info("fullscreen Pass 资源初始化完成");
    return true;
}

void VulkanResources::destroyPassResources() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }

    destroyDescriptorResources();

    if (brightnessPipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, brightnessPipeline_, nullptr);
        brightnessPipeline_ = VK_NULL_HANDLE;
    }
    if (blurPipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, blurPipeline_, nullptr);
        blurPipeline_ = VK_NULL_HANDLE;
    }
    if (compositePipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, compositePipeline_, nullptr);
        compositePipeline_ = VK_NULL_HANDLE;
    }
    if (postPipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, postPipeline_, nullptr);
        postPipeline_ = VK_NULL_HANDLE;
    }

    if (passPipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, passPipelineLayout_, nullptr);
        passPipelineLayout_ = VK_NULL_HANDLE;
    }
    if (passDescriptorSetLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, passDescriptorSetLayout_, nullptr);
        passDescriptorSetLayout_ = VK_NULL_HANDLE;
    }

    if (fullscreenVertModule_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, fullscreenVertModule_, nullptr);
        fullscreenVertModule_ = VK_NULL_HANDLE;
    }
    if (brightnessFragModule_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, brightnessFragModule_, nullptr);
        brightnessFragModule_ = VK_NULL_HANDLE;
    }
    if (blurFragModule_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, blurFragModule_, nullptr);
        blurFragModule_ = VK_NULL_HANDLE;
    }
    if (compositeFragModule_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, compositeFragModule_, nullptr);
        compositeFragModule_ = VK_NULL_HANDLE;
    }
    if (postFragModule_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, postFragModule_, nullptr);
        postFragModule_ = VK_NULL_HANDLE;
    }

    destroyFramebuffers();
    destroyRenderPasses();
}

bool VulkanResources::createPassDescriptorSetLayout() {
    if (passDescriptorSetLayout_ != VK_NULL_HANDLE) {
        return true;
    }

    VkDescriptorSetLayoutBinding bindings[4]{};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[2].binding = 2;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[3].binding = 3;
    bindings[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[3].descriptorCount = 1;
    bindings[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = static_cast<uint32_t>(sizeof(bindings) / sizeof(bindings[0]));
    layoutInfo.pBindings = bindings;

    VkResult result = vkCreateDescriptorSetLayout(
        device_,
        &layoutInfo,
        nullptr,
        &passDescriptorSetLayout_
    );
    if (result != VK_SUCCESS) {
        logSink_.Error("vkCreateDescriptorSetLayout 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool VulkanResources::createPassPipelineLayout() {
    if (passPipelineLayout_ != VK_NULL_HANDLE) {
        return true;
    }
    if (passDescriptorSetLayout_ == VK_NULL_HANDLE) {
        return false;
    }

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &passDescriptorSetLayout_;

    VkResult result = vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &passPipelineLayout_);
    if (result != VK_SUCCESS) {
        logSink_.Error("vkCreatePipelineLayout 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool VulkanResources::createShaderModules() {
    if (!createShaderModule(kFullscreenVertSpv,
                            kFullscreenVertSpvSize,
                            &fullscreenVertModule_,
                            "fullscreenVert")) {
        return false;
    }
    if (!createShaderModule(kBrightnessFragSpv,
                            kBrightnessFragSpvSize,
                            &brightnessFragModule_,
                            "brightnessFrag")) {
        return false;
    }
    if (!createShaderModule(kBlurFragSpv,
                            kBlurFragSpvSize,
                            &blurFragModule_,
                            "blurFrag")) {
        return false;
    }
    if (!createShaderModule(kCompositeFragSpv,
                            kCompositeFragSpvSize,
                            &compositeFragModule_,
                            "compositeFrag")) {
        return false;
    }
    if (!createShaderModule(kPostFragSpv,
                            kPostFragSpvSize,
                            &postFragModule_,
                            "postFrag")) {
        return false;
    }
    return true;
}

bool VulkanResources::createShaderModule(
    const uint32_t* code,
    size_t size,
    VkShaderModule* outModule,
    const char* label
) {
    if (code == nullptr || size == 0 || outModule == nullptr) {
        return false;
    }

    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = size;
    createInfo.pCode = code;

    VkResult result = vkCreateShaderModule(device_, &createInfo, nullptr, outModule);
    if (result != VK_SUCCESS) {
        logSink_.Error(std::string("vkCreateShaderModule 失败(") + label + "): " + VkResultToString(result));
        return false;
    }
    return true;
}

bool VulkanResources::createPassPipelines() {
    if (renderPass_ == VK_NULL_HANDLE || passPipelineLayout_ == VK_NULL_HANDLE) {
        return false;
    }
    if (brightnessPassRenderPass_ == VK_NULL_HANDLE ||
        bloomPassRenderPass_ == VK_NULL_HANDLE ||
        compositePassRenderPass_ == VK_NULL_HANDLE) {
        return false;
    }
    if (!createFullscreenPipeline(
            brightnessFragModule_,
            brightnessPassRenderPass_,
            "brightness",
            &brightnessPipeline_)) {
        return false;
    }
    if (!createFullscreenPipeline(
            blurFragModule_,
            bloomPassRenderPass_,
            "blur",
            &blurPipeline_)) {
        return false;
    }
    if (!createFullscreenPipeline(
            compositeFragModule_,
            compositePassRenderPass_,
            "composite",
            &compositePipeline_)) {
        return false;
    }
    if (!createFullscreenPipeline(
            postFragModule_,
            renderPass_,
            "post",
            &postPipeline_)) {
        return false;
    }
    return true;
}

bool VulkanResources::createFullscreenPipeline(
    VkShaderModule fragmentModule,
    VkRenderPass renderPass,
    const char* label,
    VkPipeline* pipeline
) {
    if (fullscreenVertModule_ == VK_NULL_HANDLE ||
        fragmentModule == VK_NULL_HANDLE ||
        pipeline == nullptr) {
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = fullscreenVertModule_;
    stages[0].pName = "main";

    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragmentModule;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    inputAssembly.primitiveRestartEnable = VK_FALSE;

    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = static_cast<float>(swapchainExtent_.height);
    viewport.width = static_cast<float>(swapchainExtent_.width);
    viewport.height = -static_cast<float>(swapchainExtent_.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;

    VkRect2D scissor{};
    scissor.offset = {0, 0};
    scissor.extent = swapchainExtent_;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.pViewports = &viewport;
    viewportState.scissorCount = 1;
    viewportState.pScissors = &scissor;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.depthClampEnable = VK_FALSE;
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_NONE;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.depthBiasEnable = VK_FALSE;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    multisampling.sampleShadingEnable = VK_FALSE;

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = VK_FALSE;
    depthStencil.depthWriteEnable = VK_FALSE;
    depthStencil.depthCompareOp = VK_COMPARE_OP_ALWAYS;

    VkPipelineColorBlendAttachmentState colorBlendAttachment{};
    colorBlendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT |
        VK_COLOR_COMPONENT_G_BIT |
        VK_COLOR_COMPONENT_B_BIT |
        VK_COLOR_COMPONENT_A_BIT;
    colorBlendAttachment.blendEnable = VK_FALSE;

    VkPipelineColorBlendStateCreateInfo colorBlending{};
    colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.logicOpEnable = VK_FALSE;
    colorBlending.attachmentCount = 1;
    colorBlending.pAttachments = &colorBlendAttachment;

    VkDynamicState dynamicStates[] = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR
    };
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount =
        static_cast<uint32_t>(sizeof(dynamicStates) / sizeof(dynamicStates[0]));
    dynamicState.pDynamicStates = dynamicStates;

    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.stageCount = 2;
    pipelineInfo.pStages = stages;
    pipelineInfo.pVertexInputState = &vertexInput;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState = &multisampling;
    pipelineInfo.pDepthStencilState = &depthStencil;
    pipelineInfo.pColorBlendState = &colorBlending;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = passPipelineLayout_;
    pipelineInfo.renderPass = renderPass;
    pipelineInfo.subpass = 0;

    VkResult result = vkCreateGraphicsPipelines(
        device_,
        VK_NULL_HANDLE,
        1,
        &pipelineInfo,
        nullptr,
        pipeline
    );
    if (result != VK_SUCCESS) {
        logSink_.Error(std::string("vkCreateGraphicsPipelines 失败(") + label + "): " +
                 VkResultToString(result));
        return false;
    }
    return true;
}

}  // namespace render_core
