#pragma once

#include <vulkan/vulkan.h>

#include "render_core/frame_context.h"
#include "render_core/render_context.h"
#include "render_core/layers/layer_render_params.h"

namespace render_core {

/**
 * Vulkan 图层基类接口。
 *
 * 用于描述图层在 Vulkan 渲染流程中的资源初始化、管线创建、Pass 录制与更新。
 * 接口设计参考 Kotlin BaseLayer，保持明确的生命周期划分。
 */
class BaseLayer {
public:
    explicit BaseLayer(float baseZ, float parallaxFactor, float rotationFactor = 0.0f)
        : baseZ_(baseZ)
        , parallaxFactor_(parallaxFactor)
        , rotationFactor_(rotationFactor) {
    }

    virtual ~BaseLayer() = default;

    BaseLayer(const BaseLayer&) = delete;
    BaseLayer& operator=(const BaseLayer&) = delete;

    // 图层属性访问器
    float baseZ() const { return baseZ_; }
    float parallaxFactor() const { return parallaxFactor_; }
    float rotationFactor() const { return rotationFactor_; }

    /**
     * 初始化图层资源（与设备相关）。
     *
     * @param context Render Core 运行时上下文
     * @return 是否初始化成功
     */
    virtual bool initialize(const RenderContext& context) = 0;

    /**
     * 创建图形管线（与 RenderPass 兼容）。
     *
     * @param context Render Core 运行时上下文
     * @param colorRenderPass Color Pass 渲染通道
     * @param brightnessRenderPass Brightness Pass 渲染通道
     * @param rainRenderPass Rain Pass 渲染通道（可选，用于雨滴图层）
     * @return 是否创建成功
     */
    virtual bool createPipelines(
        const RenderContext& context,
        VkRenderPass colorRenderPass,
        VkRenderPass brightnessRenderPass,
        VkRenderPass rainRenderPass = VK_NULL_HANDLE
    ) = 0;

    /**
     * 录制计算 Pass 命令（仅当 needsComputePass() 返回 true 时调用）。
     *
     * @param commandBuffer 目标命令缓冲
     * @param frame 帧上下文
     * @return 是否录制成功
     */
    virtual bool recordComputePass(
        VkCommandBuffer commandBuffer,
        const FrameContext& frame
    ) {
        // 默认空实现，不需要 compute pass 的图层无需重写
        return true;
    }

    /**
     * 录制颜色 Pass 绘制命令。
     *
     * 约束：仅录制 draw/bindPipeline/bindDescriptorSet 等命令，
     * 禁止调用 vkCmdBeginRenderPass/vkCmdEndRenderPass（由 PassRecorder 管理）。
     *
     * @param commandBuffer 目标命令缓冲（已处于 RenderPass 内）
     * @param frame 帧上下文
     * @param params 图层渲染参数
     * @return 是否录制成功
     */
    virtual bool recordColorPass(
        VkCommandBuffer commandBuffer,
        const FrameContext& frame,
        const LayerRenderParams& params
    ) = 0;

    /**
     * 录制亮度 Pass 绘制命令（默认空实现）。
     *
     * 约束：仅录制 draw/bindPipeline/bindDescriptorSet 等命令，
     * 禁止调用 vkCmdBeginRenderPass/vkCmdEndRenderPass（由 PassRecorder 管理）。
     *
     * @param commandBuffer 目标命令缓冲（已处于 RenderPass 内）
     * @param frame 帧上下文
     * @param params 图层渲染参数
     * @return 是否录制成功
     */
    virtual bool recordBrightnessPass(
        VkCommandBuffer commandBuffer,
        const FrameContext& frame,
        const LayerRenderParams& params
    ) {
        // 默认空实现，不需要亮度 Pass 的图层无需重写
        return true;
    }

    /**
     * 录制雨滴 Pass 绘制命令（默认空实现）。
     *
     * 输出雨滴法线贴图：RG=法线xy偏移, B=法线z, A=遮罩强度。
     * 用于 Post Pass 中的折射效果。
     *
     * @param commandBuffer 目标命令缓冲（已处于 RenderPass 内）
     * @param frame 帧上下文
     * @return 是否录制成功
     */
    virtual bool recordRainPass(
        VkCommandBuffer commandBuffer,
        const FrameContext& frame
    ) {
        // 默认空实现，不需要雨滴 Pass 的图层无需重写
        return true;
    }

    /**
     * 更新图层状态（仿真/时间推进）。
     *
     * @param deltaSeconds 经过的时间（秒）
     */
    virtual void update(float deltaSeconds) = 0;

    /**
     * 释放图层资源。
     */
    virtual void cleanup() = 0;

    /**
     * 是否需要执行 Brightness Pass（默认为 false）。
     */
    virtual bool needsBrightnessPass() const { return false; }

    /**
     * 是否需要执行 Compute Pass（默认为 false）。
     */
    virtual bool needsComputePass() const { return false; }

    /**
     * 是否需要执行 Rain Pass（默认为 false）。
     */
    virtual bool needsRainPass() const { return false; }

private:
    float baseZ_ = 0.0f;
    float parallaxFactor_ = 0.0f;
    float rotationFactor_ = 0.0f;
};

}  // namespace render_core
