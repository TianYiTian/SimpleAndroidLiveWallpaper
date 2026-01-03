#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include <vulkan/vulkan.h>

#include "render_core/layers/base_layer.h"
#include "render_core/log_sink.h"
#include "render_core/render_context.h"

namespace render_core {

/**
 * 边缘提取模式（对应 Kotlin EdgeMode）。
 */
enum class EdgeMode {
    kSimple = 0,
    kDetailed = 1
};

/**
 * 位图纹理数据（由 JNI 注入 RGBA 像素）。
 */
struct BitmapTextureData {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;
};

/**
 * BitmapLayer 参数（覆盖 Kotlin 构造参数）。
 */
struct BitmapLayerConfig {
    float top = 1.0f;
    float bottom = -1.0f;
    float left = -1.0f;
    float right = 1.0f;

    float baseZ = -1.0f;
    float parallaxFactor = 0.0f;
    float rotationFactor = 0.0f;

    bool enableEdgeGlow = false;
    EdgeMode edgeMode = EdgeMode::kDetailed;
    float edgeThreshold = 0.1f;
    float edgeGlowIntensity = 1.0f;

    bool highlightFrame = false;
    float frameWidth = 0.02f;
    std::array<float, 3> frameColor{1.0f, 1.0f, 1.0f};
    float frameGlowIntensity = 1.5f;
    bool frameOutside = false;

    // 预分配的 UBO 数量（与多帧并行/交换链数量对齐）
    uint32_t maxFramesInFlight = 2;
};

/**
 * Bitmap 图层（Vulkan 实现）。
 */
class BitmapLayer : public BaseLayer {
public:
    BitmapLayer(const BitmapLayerConfig& config, BitmapTextureData textureData);

    bool initialize(const RenderContext& context) override;
    bool createPipelines(
        const RenderContext& context,
        VkRenderPass colorRenderPass,
        VkRenderPass brightnessRenderPass,
        VkRenderPass rainRenderPass = VK_NULL_HANDLE
    ) override;
    bool recordColorPass(
        VkCommandBuffer commandBuffer,
        const FrameContext& frame,
        const LayerRenderParams& params
    ) override;
    bool recordBrightnessPass(
        VkCommandBuffer commandBuffer,
        const FrameContext& frame,
        const LayerRenderParams& params
    ) override;
    void update(float deltaSeconds) override;
    void cleanup() override;

    bool needsBrightnessPass() const override;

private:
    bool createTexture();
    bool createVertexBuffers();
    bool createUniformBuffer();
    bool createDescriptorSetLayout();
    bool createDescriptorPool();
    bool allocateDescriptorSet();
    bool updateDescriptorSet();
    bool createPipelineLayout();
    bool createPipelinesInternal(VkRenderPass colorRenderPass, VkRenderPass brightnessRenderPass);
    bool createShaderModule(const uint32_t* code, size_t size, VkShaderModule* outModule);
    bool createBuffer(
        VkDeviceSize size,
        VkBufferUsageFlags usage,
        VkMemoryPropertyFlags properties,
        VkBuffer* buffer,
        VkDeviceMemory* memory
    );
    bool createImage(
        uint32_t width,
        uint32_t height,
        VkFormat format,
        VkImageTiling tiling,
        VkImageUsageFlags usage,
        VkMemoryPropertyFlags properties,
        VkImage* image,
        VkDeviceMemory* memory
    );
    bool createImageView(VkImage image, VkFormat format, VkImageView* outView);
    bool createSampler();
    bool beginSingleTimeCommands(VkCommandBuffer* outCommandBuffer);
    bool endSingleTimeCommands(VkCommandBuffer commandBuffer);
    bool transitionImageLayout(
        VkCommandBuffer commandBuffer,
        VkImage image,
        VkImageLayout oldLayout,
        VkImageLayout newLayout
    );
    bool copyBufferToImage(
        VkCommandBuffer commandBuffer,
        VkBuffer buffer,
        VkImage image,
        uint32_t width,
        uint32_t height
    );
    bool ensureUploadContext();
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties);
    bool updateUbo(const LayerRenderParams& params, float frameWidthOverride, uint32_t frameIndex);
    void buildModelMatrix(
        float* outMatrix,
        const LayerRenderParams& params,
        float offsetX,
        float offsetY,
        float rotationAngle
    ) const;
    void setViewportAndScissor(VkCommandBuffer commandBuffer, const VkExtent2D& extent) const;

private:
    BitmapLayerConfig config_;
    BitmapTextureData textureData_;

    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    LogSink logSink_ = CreateNullLogSink();

    uint32_t graphicsQueueFamilyIndex_ = UINT32_MAX;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkCommandPool uploadCommandPool_ = VK_NULL_HANDLE;

    VkImage textureImage_ = VK_NULL_HANDLE;
    VkDeviceMemory textureMemory_ = VK_NULL_HANDLE;
    VkImageView textureView_ = VK_NULL_HANDLE;
    VkSampler textureSampler_ = VK_NULL_HANDLE;

    VkBuffer contentVertexBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory contentVertexMemory_ = VK_NULL_HANDLE;
    VkBuffer extendedVertexBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory extendedVertexMemory_ = VK_NULL_HANDLE;
    uint32_t contentVertexCount_ = 0;
    uint32_t extendedVertexCount_ = 0;
    float texFrameWidth_ = 0.0f;

    struct PerFrameUbo {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        void* mapped = nullptr;
        VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    };
    std::vector<PerFrameUbo> perFrameUbos_;
    uint32_t maxFramesInFlight_ = 0;

    VkDescriptorSetLayout descriptorSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;

    VkPipeline colorPipeline_ = VK_NULL_HANDLE;
    VkPipeline edgePipeline_ = VK_NULL_HANDLE;
    VkPipeline framePipeline_ = VK_NULL_HANDLE;
};

}  // namespace render_core
