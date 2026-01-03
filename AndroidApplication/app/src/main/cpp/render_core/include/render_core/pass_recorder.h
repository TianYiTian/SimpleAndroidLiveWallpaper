#pragma once

#include <vector>
#include <vulkan/vulkan.h>

#include "render_core/debug_view.h"
#include "render_core/frame_context.h"
#include "render_core/fullscreen_pass_params.h"
#include "render_core/layers/base_layer.h"
#include "render_core/layers/layer_render_params.h"
#include "render_core/log_sink.h"
#include "render_core/vulkan_resources.h"

namespace render_core {

/**
 * Pass 录制器。
 * 负责将多 Pass 渲染流程录制到命令缓冲中。
 * 平台层通过 FrameContext 提供帧级状态，PassRecorder 负责具体的 Pass 录制逻辑。
 */
class PassRecorder {
public:
    PassRecorder(VulkanResources& resources, LogSink logSink);
    ~PassRecorder() = default;

    PassRecorder(const PassRecorder&) = delete;
    PassRecorder& operator=(const PassRecorder&) = delete;

    /**
     * 设置图层列表。
     * PassRecorder 在 Compute/Color/Brightness Pass 中遍历调用各图层的录制方法。
     *
     * 生命周期契约：
     * - PassRecorder 不获取图层所有权，调用者需保证图层在 RecordFrame 期间有效
     * - 图层列表的更新应在渲染线程进行，避免与 RecordFrame 并发
     *
     * @param layers 图层指针列表
     */
    void setLayers(const std::vector<BaseLayer*>& layers);

    /**
     * 录制完整的多 Pass 渲染帧。
     * Pass 顺序：Compute -> Color -> Brightness -> BlurH -> BlurV -> Composite -> Post
     *
     * @param frame 帧上下文
     * @param config Pass 配置
     * @param swapchainFramebuffer 交换链帧缓冲（用于 Post Pass）
     * @param swapchainRenderPass 交换链渲染通道（用于 Post Pass）
     * @return 录制是否成功
     */
    bool RecordFrame(
        const FrameContext& frame,
        const PassConfig& config,
        VkFramebuffer swapchainFramebuffer,
        VkRenderPass swapchainRenderPass
    );

private:
    bool recordFullscreenPass(VkCommandBuffer cmd, const FullscreenPassParams& params);
    bool recordComputePass(VkCommandBuffer cmd, const FrameContext& frame);
    bool recordColorPass(VkCommandBuffer cmd, const FrameContext& frame, const PassConfig& config);
    bool recordBrightnessPass(VkCommandBuffer cmd, const FrameContext& frame, const PassConfig& config);
    bool recordBlurHPass(VkCommandBuffer cmd, const FrameContext& frame);
    bool recordBlurVPass(VkCommandBuffer cmd, const FrameContext& frame);
    bool recordCompositePass(VkCommandBuffer cmd, const FrameContext& frame);
    bool recordRainPass(VkCommandBuffer cmd, const FrameContext& frame);
    bool recordPostPass(
        VkCommandBuffer cmd,
        const FrameContext& frame,
        VkFramebuffer swapchainFramebuffer,
        VkRenderPass swapchainRenderPass
    );

    VulkanResources& resources_;
    LogSink logSink_;
    std::vector<BaseLayer*> layers_;

    // 平滑后的偏移、旋转参数（在渲染线程中维护，参考 CircleRenderer.kt）
    float smoothedOffsetX_ = 0.0f;
    float smoothedOffsetY_ = 0.0f;
    float smoothedRotationAngle_ = 0.0f;
    float smoothedRotationAxisX_ = 0.0f;
    float smoothedRotationAxisY_ = 0.0f;
    float smoothedRotationAxisZ_ = 1.0f;

    // 当前帧计算出的图层渲染参数（供多个 Pass 共享）
    LayerRenderParams currentFrameParams_;
};

}  // namespace render_core
