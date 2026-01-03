#pragma once

#include <array>
#include <vector>
#include <vulkan/vulkan.h>

#include "render_core/layers/base_layer.h"
#include "render_core/compute_pipeline_manager.h"
#include "render_core/storage_buffer.h"
#include "render_core/log_sink.h"

namespace render_core {

/**
 * 闪电图层配置参数。
 */
struct LightningLayerConfig {
    float baseZ = -1.0f;

    // 闪电生成参数
    int intensity = 2;              // 同时最大闪电数 (1-5)
    float frequency = 2.0f;         // 生成间隔（秒）
    float trunkWidth = 0.012f;      // 主干宽度 (NDC)
    float branchWidthScale = 0.5f;  // 分支宽度系数
    float trunkLengthScale = 0.8f;  // 主干长度（屏幕高度比例）
    float branchProbability = 0.4f; // 分支概率
    float turbulenceStrength = 0.2f;// 扭曲强度

    // 分支控制参数
    int branchCountMin = 1;
    int branchCountMax = 2;
    float branchLengthMin = 0.5f;
    float branchLengthMax = 0.7f;
    int minBranchSegments = 3;
    int maxBranchDepth = 3;

    // 颜色参数
    std::array<float, 3> lightningColor{0.7f, 0.9f, 1.0f};
    std::array<float, 3> glowColor{1.0f, 1.0f, 1.0f};
    float glowIntensity = 3.0f;

    // 帧数配置
    uint32_t maxFramesInFlight = 2;
};

/**
 * 闪电图层（Vulkan 实现）。
 *
 * 特点：
 * - 使用 Compute Shader 进行 GPU 并行闪电生成和动画
 * - 程序化生成真实的分叉闪电效果
 * - 支持 Color Pass 和 Brightness Pass 渲染
 */
class LightningLayer : public BaseLayer {
public:
    explicit LightningLayer(const LightningLayerConfig& config);

    bool initialize(const RenderContext& context) override;
    bool createPipelines(
        const RenderContext& context,
        VkRenderPass colorRenderPass,
        VkRenderPass brightnessRenderPass,
        VkRenderPass rainRenderPass = VK_NULL_HANDLE
    ) override;

    bool recordComputePass(
        VkCommandBuffer commandBuffer,
        const FrameContext& frame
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

    bool needsBrightnessPass() const override { return true; }
    bool needsComputePass() const override { return true; }

    void setAspectRatio(float aspectRatio);

private:
    // Shader 模块创建
    bool createShaderModules();
    bool createShaderModule(const uint32_t* code, size_t size, VkShaderModule* outModule);

    // 资源创建
    bool createSegmentBuffer();
    bool createStateBuffer();
    bool createConfigBuffer();
    bool createColorBuffer();
    bool createDescriptorSetLayout();
    bool createDescriptorPool();
    bool allocateDescriptorSets();
    bool updateDescriptorSets();

    // 管线创建
    bool createComputePipelineLayout();
    bool createGraphicsPipelineLayout();
    bool createComputePipeline();
    bool createGraphicsPipelines(VkRenderPass colorRenderPass, VkRenderPass brightnessRenderPass);

    // 辅助函数
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties);
    void updateConfigBuffer();
    void updateColorBuffer();
    void calculateColorGradient();
    void updatePushConstants(VkCommandBuffer cmd, bool isCompute);

    // 内存屏障
    void insertComputeToGraphicsBarrier(VkCommandBuffer cmd);

private:
    LightningLayerConfig config_;

    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    LogSink logSink_ = CreateNullLogSink();

    // 时间追踪
    float accumulatedTime_ = 0.0f;
    float deltaTime_ = 0.0f;

    // 正交投影补偿因子
    float compensationX_ = 1.0f;
    float compensationY_ = 1.0f;

    // 常量
    static constexpr int MAX_SEGMENTS_PER_LIGHTNING = 8000;
    static constexpr int SEGMENT_STRIDE = 40; // 10 floats * 4 bytes
    static constexpr int WORK_GROUP_SIZE = 256;

    int maxConcurrentLightning_ = 2;
    int totalSegments_ = 0;

    // Shader 模块
    VkShaderModule computeShaderModule_ = VK_NULL_HANDLE;
    VkShaderModule colorVertShaderModule_ = VK_NULL_HANDLE;
    VkShaderModule colorFragShaderModule_ = VK_NULL_HANDLE;
    VkShaderModule brightVertShaderModule_ = VK_NULL_HANDLE;
    VkShaderModule brightFragShaderModule_ = VK_NULL_HANDLE;

    // Storage Buffers
    StorageBuffer segmentBuffer_;   // binding 0: 闪电段数据
    StorageBuffer stateBuffer_;     // binding 1: 状态数据

    // Uniform Buffers (per frame)
    struct PerFrameUbo {
        VkBuffer configBuffer = VK_NULL_HANDLE;     // binding 2: 配置
        VkDeviceMemory configMemory = VK_NULL_HANDLE;
        void* configMapped = nullptr;

        VkBuffer colorBuffer = VK_NULL_HANDLE;      // binding 3: 颜色
        VkDeviceMemory colorMemory = VK_NULL_HANDLE;
        void* colorMapped = nullptr;

        VkBuffer brightnessConfigBuffer = VK_NULL_HANDLE;  // binding 4: 亮度配置
        VkDeviceMemory brightnessConfigMemory = VK_NULL_HANDLE;
        void* brightnessConfigMapped = nullptr;

        VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    };
    std::vector<PerFrameUbo> perFrameUbos_;
    uint32_t maxFramesInFlight_ = 0;

    // 计算出的颜色梯度
    std::array<float, 4> coreColor_{1.0f, 0.99f, 1.0f, 0.0f};
    std::array<float, 4> innerColor_{0.9f, 0.95f, 1.0f, 0.0f};
    std::array<float, 4> outerColor_{0.7f, 0.8f, 1.0f, 0.0f};
    std::array<float, 4> scatterColor_{0.5f, 0.6f, 0.8f, 0.0f};

    // Descriptor (着色器使用 set = 1，所以需要两个 layout)
    VkDescriptorSetLayout emptyDescriptorSetLayout_ = VK_NULL_HANDLE;  // set 0 占位符
    VkDescriptorSetLayout descriptorSetLayout_ = VK_NULL_HANDLE;       // set 1 实际布局
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;

    // 管线布局
    VkPipelineLayout computePipelineLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout graphicsPipelineLayout_ = VK_NULL_HANDLE;

    // 管线
    ComputePipelineManager computePipelineManager_;
    VkPipeline computePipeline_ = VK_NULL_HANDLE;
    VkPipeline colorPipeline_ = VK_NULL_HANDLE;
    VkPipeline brightnessPipeline_ = VK_NULL_HANDLE;
};

}  // namespace render_core
