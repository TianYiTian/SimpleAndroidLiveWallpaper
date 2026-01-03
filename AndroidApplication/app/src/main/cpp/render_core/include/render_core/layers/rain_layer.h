#pragma once

#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

#include <vulkan/vulkan.h>

#include "render_core/layers/base_layer.h"
#include "render_core/log_sink.h"
#include "render_core/storage_buffer.h"

namespace render_core {

/**
 * RainLayer 参数配置。
 */
struct RainLayerConfig {
    float baseZ = -1.0f;
    int maxDrops = 48;
    uint32_t maxFramesInFlight = 2;
    float radiusMinPx = 12.0f;
    float radiusMaxPx = 28.0f;
    float speedMinPx = 120.0f;
    float speedMaxPx = 320.0f;
    float edgeSoftness = 0.5f;
    float renderScale = 1.0f;  // 雨滴离屏目标缩放（0.25-1.0，1.0 为全分辨率）
    float stretch = 1.6f;
    float tailAlpha = 0.25f;
};

/**
 * 雨滴图层（Vulkan 实现）。
 *
 * 特点：
 * - CPU 负责雨滴运动与重生
 * - 使用 SSBO + 实例化绘制输出雨滴法线与遮罩
 * - 仅渲染到 Rain Target，供 Post Pass 折射
 */
class RainLayer : public BaseLayer {
public:
    explicit RainLayer(const RainLayerConfig& config);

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

    /**
     * 录制 Rain Pass 绘制命令。
     */
    bool recordRainPass(VkCommandBuffer commandBuffer, const FrameContext& frame) override;

    void update(float deltaSeconds) override;
    void cleanup() override;

    bool needsBrightnessPass() const override { return false; }
    bool needsComputePass() const override { return false; }
    bool needsRainPass() const override { return true; }

private:
    struct DropState {
        float x;
        float y;
        float radius;
        float speed;
    };

    struct alignas(16) RainDropGpu {
        float centerX;
        float centerY;
        float radiusX;
        float radiusY;
    };

    bool createDropBuffer();
    bool createDescriptorSetLayout();
    bool createDescriptorPool();
    bool allocateDescriptorSet();
    bool updateDescriptorSet();
    bool createPipelineLayout();
    bool createPipeline(VkRenderPass rainRenderPass);
    bool createShaderModules();
    bool createShaderModule(const uint32_t* code, size_t size, VkShaderModule* outModule);

    void ensureExtent(const VkExtent2D& extent);
    void respawnDrops();
    DropState makeRandomDrop(bool spawnFromTop);
    void updateDrops(float deltaSeconds);
    void uploadDrops(uint32_t frameIndex);
    float randRange(float minValue, float maxValue);

    void setViewportAndScissor(VkCommandBuffer commandBuffer, const VkExtent2D& extent) const;

private:
    RainLayerConfig config_;

    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    LogSink logSink_ = CreateNullLogSink();

    VkExtent2D currentExtent_{};
    int maxDrops_ = 0;
    uint32_t maxFramesInFlight_ = 0;

    std::vector<DropState> drops_;
    std::vector<StorageBuffer> dropBuffers_;
    std::vector<RainDropGpu*> mappedDrops_;

    VkDescriptorSetLayout emptyDescriptorSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptorSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> descriptorSets_;

    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline rainPipeline_ = VK_NULL_HANDLE;
    VkShaderModule vertShaderModule_ = VK_NULL_HANDLE;
    VkShaderModule fragShaderModule_ = VK_NULL_HANDLE;

    std::mt19937 rng_;
};

}  // namespace render_core
