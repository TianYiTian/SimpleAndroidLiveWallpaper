#pragma once

#include <cstddef>

#include <vulkan/vulkan.h>

#include "render_core/log_sink.h"
#include "render_core/offscreen_targets.h"
#include "render_core/render_context.h"

namespace render_core {

/**
 * Vulkan 资源管理器。
 *
 * 负责离屏渲染目标和全屏 Pass 资源的创建、管理和销毁。
 * 由平台层通过 RenderContext 和 SwapchainInfo 初始化。
 */
class VulkanResources {
public:
    VulkanResources() = default;
    ~VulkanResources() = default;

    VulkanResources(const VulkanResources&) = delete;
    VulkanResources& operator=(const VulkanResources&) = delete;

    bool Initialize(const RenderContext& context, const SwapchainInfo& swapchainInfo);
    void Destroy();

    const OffscreenTargets& GetOffscreenTargets() const;
    VkFormat GetOffscreenColorFormat() const;
    VkFormat GetDepthFormat() const;

    VkRenderPass GetColorPassRenderPass() const;
    VkRenderPass GetBrightnessPassRenderPass() const;
    VkRenderPass GetBloomPassRenderPass() const;
    VkRenderPass GetCompositePassRenderPass() const;
    VkRenderPass GetRainPassRenderPass() const;

    VkFramebuffer GetColorPassFramebuffer() const;
    VkFramebuffer GetBrightnessFramebuffer() const;
    VkFramebuffer GetBlurFramebufferA() const;
    VkFramebuffer GetBlurFramebufferB() const;
    VkFramebuffer GetCompositeFramebuffer() const;
    VkFramebuffer GetRainFramebuffer() const;
    VkImageView GetRainImageView() const;

    VkDescriptorSetLayout GetPassDescriptorSetLayout() const;
    VkPipelineLayout GetPassPipelineLayout() const;

    VkPipeline GetBrightnessPipeline() const;
    VkPipeline GetBlurPipeline() const;
    VkPipeline GetCompositePipeline() const;
    VkPipeline GetPostPipeline() const;

    VkDescriptorSet GetBrightnessDescriptorSet() const;
    VkDescriptorSet GetBlurHDescriptorSet() const;
    VkDescriptorSet GetBlurVDescriptorSet() const;
    VkDescriptorSet GetCompositeDescriptorSet() const;
    VkDescriptorSet GetPostDescriptorSet() const;
    VkDescriptorSet GetDebugColorDescriptorSet() const;
    VkDescriptorSet GetDebugBrightnessDescriptorSet() const;
    VkDescriptorSet GetDebugBlurDescriptorSet() const;
    VkDescriptorSet GetDebugCompositeDescriptorSet() const;

private:
    bool createOffscreenTargets();
    void destroyOffscreenTargets();
    bool createOffscreenImage(
        OffscreenImage* target,
        VkFormat format,
        VkImageUsageFlags usage,
        VkImageAspectFlags aspect,
        uint32_t width,
        uint32_t height,
        const char* label
    );
    void destroyOffscreenImage(OffscreenImage* target);

    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties);
    bool supportsFormatFeatures(VkFormat format, VkFormatFeatureFlags features);
    VkFormat chooseColorFormat();
    VkFormat chooseDepthFormat();

    bool createPassResources();
    void destroyPassResources();
    bool createRenderPasses();
    void destroyRenderPasses();
    bool createFramebuffers();
    void destroyFramebuffers();
    bool createPassDescriptorSetLayout();
    bool createPassPipelineLayout();
    bool createShaderModules();
    bool createShaderModule(
        const uint32_t* code,
        size_t size,
        VkShaderModule* outModule,
        const char* label
    );
    bool createPassPipelines();
    bool createFullscreenPipeline(
        VkShaderModule fragmentModule,
        VkRenderPass renderPass,
        const char* label,
        VkPipeline* pipeline
    );
    bool createDescriptorResources();
    void destroyDescriptorResources();
    bool createSampler();
    bool createDescriptorPool();
    bool allocateDescriptorSets();
    bool createUniformBuffer(VkDeviceSize size, VkBuffer* buffer, VkDeviceMemory* memory);
    bool updateDescriptorSet(
        VkDescriptorSet descriptorSet,
        VkImageView texture0,
        VkImageView texture1,
        VkImageView texture2,
        VkBuffer uniformBuffer
    );

private:
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkFormat swapchainFormat_ = VK_FORMAT_UNDEFINED;
    VkExtent2D swapchainExtent_{};
    float rainRenderScale_ = 1.0f;
    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    VkRenderPass colorPassRenderPass_ = VK_NULL_HANDLE;
    VkRenderPass brightnessPassRenderPass_ = VK_NULL_HANDLE;
    VkRenderPass bloomPassRenderPass_ = VK_NULL_HANDLE;
    VkRenderPass compositePassRenderPass_ = VK_NULL_HANDLE;
    VkRenderPass rainPassRenderPass_ = VK_NULL_HANDLE;

    VkFramebuffer colorPassFramebuffer_ = VK_NULL_HANDLE;
    VkFramebuffer brightnessFramebuffer_ = VK_NULL_HANDLE;
    VkFramebuffer blurFramebufferA_ = VK_NULL_HANDLE;
    VkFramebuffer blurFramebufferB_ = VK_NULL_HANDLE;
    VkFramebuffer compositeFramebuffer_ = VK_NULL_HANDLE;
    VkFramebuffer rainFramebuffer_ = VK_NULL_HANDLE;

    VkFormat selectedBloomFormat_ = VK_FORMAT_UNDEFINED;
    VkFormat offscreenColorFormat_ = VK_FORMAT_UNDEFINED;
    VkFormat depthFormat_ = VK_FORMAT_UNDEFINED;
    OffscreenTargets offscreenTargets_{};

    VkDescriptorSetLayout passDescriptorSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout passPipelineLayout_ = VK_NULL_HANDLE;

    VkShaderModule fullscreenVertModule_ = VK_NULL_HANDLE;
    VkShaderModule brightnessFragModule_ = VK_NULL_HANDLE;
    VkShaderModule blurFragModule_ = VK_NULL_HANDLE;
    VkShaderModule compositeFragModule_ = VK_NULL_HANDLE;
    VkShaderModule postFragModule_ = VK_NULL_HANDLE;

    VkPipeline brightnessPipeline_ = VK_NULL_HANDLE;
    VkPipeline blurPipeline_ = VK_NULL_HANDLE;
    VkPipeline compositePipeline_ = VK_NULL_HANDLE;
    VkPipeline postPipeline_ = VK_NULL_HANDLE;

    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
    VkDescriptorSet brightnessDescriptorSet_ = VK_NULL_HANDLE;
    VkDescriptorSet blurHDescriptorSet_ = VK_NULL_HANDLE;
    VkDescriptorSet blurVDescriptorSet_ = VK_NULL_HANDLE;
    VkDescriptorSet compositeDescriptorSet_ = VK_NULL_HANDLE;
    VkDescriptorSet postDescriptorSet_ = VK_NULL_HANDLE;
    VkDescriptorSet debugColorDescriptorSet_ = VK_NULL_HANDLE;
    VkDescriptorSet debugBrightnessDescriptorSet_ = VK_NULL_HANDLE;
    VkDescriptorSet debugBlurDescriptorSet_ = VK_NULL_HANDLE;
    VkDescriptorSet debugCompositeDescriptorSet_ = VK_NULL_HANDLE;

    VkBuffer brightnessUniformBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory brightnessUniformMemory_ = VK_NULL_HANDLE;
    VkBuffer blurHUniformBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory blurHUniformMemory_ = VK_NULL_HANDLE;
    VkBuffer blurVUniformBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory blurVUniformMemory_ = VK_NULL_HANDLE;
    VkBuffer compositeUniformBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory compositeUniformMemory_ = VK_NULL_HANDLE;
    VkBuffer postUniformBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory postUniformMemory_ = VK_NULL_HANDLE;
    VkBuffer debugUniformBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory debugUniformMemory_ = VK_NULL_HANDLE;

    LogSink logSink_ = CreateNullLogSink();
};

}  // namespace render_core
