#include "render_core/pass_recorder.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "render_core/layers/rain_layer.h"
#include "render_core/vk_utils.h"

namespace render_core {

/**
 * 创建正交投影矩阵（匹配 GLES 的 Matrix.orthoM）
 * @param aspectRatio 宽高比
 * @param left 左边界（默认 -aspectRatio）
 * @param right 右边界（默认 aspectRatio）
 * @param bottom 下边界（默认 -1.0）
 * @param top 上边界（默认 1.0）
 * @param near 近裁剪面（默认 0.1，与 GLES 一致）
 * @param far 远裁剪面（默认 20.0，与 GLES 一致）
 * @return 16个元素的列主序投影矩阵
 */
static std::array<float, 16> createOrthographicMatrix(
    float aspectRatio,
    float left = 0.0f,
    float right = 0.0f,
    float bottom = -1.0f,
    float top = 1.0f,
    float near = 0.1f,
    float far = 20.0f
) {
    // 如果 left 和 right 为默认值 0，则使用 aspectRatio 计算
    if (left == 0.0f && right == 0.0f) {
        left = -aspectRatio;
        right = aspectRatio;
    }

    float rl = right - left;
    float tb = top - bottom;
    float fn = far - near;

    // 防止除零（理论上不应发生，但增加鲁棒性）
    if (rl == 0.0f || tb == 0.0f || fn == 0.0f) {
        // 返回单位矩阵
        return {
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f
        };
    }

    // Vulkan 使用 [0,1] 深度范围，OpenGL 使用 [-1,1]
    // 标准正交投影矩阵（列主序，下面每4个元素为矩阵的一列）：
    // 列0: [2/rl, 0, 0, 0]
    // 列1: [0, 2/tb, 0, 0]
    // 列2: [0, 0, -1/fn, 0]           <- Vulkan 深度映射 [near,far]→[0,1]
    // 列3: [-(r+l)/rl, -(t+b)/tb, -near/fn, 1]
    return {
        2.0f / rl,              0.0f,                   0.0f,           0.0f,
        0.0f,                   2.0f / tb,              0.0f,           0.0f,
        0.0f,                   0.0f,                   -1.0f / fn,     0.0f,
        -(right + left) / rl,   -(top + bottom) / tb,   -near / fn,     1.0f
    };
}

PassRecorder::PassRecorder(VulkanResources& resources, LogSink logSink)
    : resources_(resources)
    , logSink_(logSink) {
}

void PassRecorder::setLayers(const std::vector<BaseLayer*>& layers) {
    layers_ = layers;
}

bool PassRecorder::RecordFrame(
    const FrameContext& frame,
    const PassConfig& config,
    VkFramebuffer swapchainFramebuffer,
    VkRenderPass swapchainRenderPass
) {
    VkCommandBuffer cmd = frame.commandBuffer;

    if (resources_.GetPassPipelineLayout() == VK_NULL_HANDLE) {
        logSink_.Error("RecordFrame 失败：PassPipelineLayout 无效");
        return false;
    }

    if (!recordComputePass(cmd, frame)) {
        logSink_.Error("RecordFrame 失败：Compute Pass 录制失败");
        return false;
    }
    if (!recordColorPass(cmd, frame, config)) {
        logSink_.Error("RecordFrame 失败：Color Pass 录制失败");
        return false;
    }
    if (!recordBrightnessPass(cmd, frame, config)) {
        logSink_.Error("RecordFrame 失败：Brightness Pass 录制失败");
        return false;
    }
    if (!recordBlurHPass(cmd, frame)) {
        logSink_.Error("RecordFrame 失败：Blur H Pass 录制失败");
        return false;
    }
    if (!recordBlurVPass(cmd, frame)) {
        logSink_.Error("RecordFrame 失败：Blur V Pass 录制失败");
        return false;
    }
    if (!recordCompositePass(cmd, frame)) {
        logSink_.Error("RecordFrame 失败：Composite Pass 录制失败");
        return false;
    }
    if (!recordRainPass(cmd, frame)) {
        logSink_.Error("RecordFrame 失败：Rain Pass 录制失败");
        return false;
    }
    if (!recordPostPass(cmd, frame, swapchainFramebuffer, swapchainRenderPass)) {
        logSink_.Error("RecordFrame 失败：Post Pass 录制失败");
        return false;
    }

    logSink_.Debug("frame.pass.order Compute->Color->Brightness->BlurH->BlurV->Composite->Rain->Post");
    return true;
}

bool PassRecorder::recordComputePass(VkCommandBuffer cmd, const FrameContext& frame) {
    bool allLayersSucceeded = true;
    for (BaseLayer* layer : layers_) {
        if (layer == nullptr) continue;
        if (!layer->needsComputePass()) continue;
        if (!layer->recordComputePass(cmd, frame)) {
            logSink_.Error("图层 recordComputePass 失败");
            allLayersSucceeded = false;
        }
    }
    return allLayersSucceeded;
}

bool PassRecorder::recordFullscreenPass(VkCommandBuffer cmd, const FullscreenPassParams& params) {
    if (params.renderPass == VK_NULL_HANDLE ||
        params.framebuffer == VK_NULL_HANDLE ||
        params.pipeline == VK_NULL_HANDLE ||
        params.descriptorSet == VK_NULL_HANDLE) {
        logSink_.Error("recordFullscreenPass 失败：参数包含无效句柄");
        return false;
    }

    if (params.clearCount > 0 && params.clearValue == nullptr) {
        logSink_.Error("recordFullscreenPass 失败：clearCount > 0 但 clearValue 为 nullptr");
        return false;
    }

    VkExtent2D extent = params.extent;
    if (extent.width == 0 || extent.height == 0) {
        logSink_.Error("recordFullscreenPass 失败：extent 为 0");
        return false;
    }

    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = static_cast<float>(extent.height);
    viewport.width = static_cast<float>(extent.width);
    viewport.height = -static_cast<float>(extent.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;

    VkRect2D scissor{};
    scissor.offset = {0, 0};
    scissor.extent = extent;

    if (params.targetImage != VK_NULL_HANDLE) {
        TransitionImageLayout(
            cmd,
            params.targetImage,
            params.oldLayout,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT
        );
    }

    VkRenderPassBeginInfo passInfo{};
    passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    passInfo.renderPass = params.renderPass;
    passInfo.framebuffer = params.framebuffer;
    passInfo.renderArea.offset = {0, 0};
    passInfo.renderArea.extent = extent;
    passInfo.clearValueCount = params.clearCount;
    passInfo.pClearValues = params.clearValue;

    vkCmdBeginRenderPass(cmd, &passInfo, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, params.pipeline);

    VkPipelineLayout passLayout = resources_.GetPassPipelineLayout();
    if (passLayout == VK_NULL_HANDLE) {
        logSink_.Error("recordFullscreenPass 失败：PassPipelineLayout 无效");
        vkCmdEndRenderPass(cmd);
        return false;
    }

    vkCmdBindDescriptorSets(
        cmd,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        passLayout,
        0,
        1,
        &params.descriptorSet,
        0,
        nullptr
    );

    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdDraw(cmd, 3, 1, 0, 0);  // 全屏三角形
    vkCmdEndRenderPass(cmd);

    return true;
}

bool PassRecorder::recordColorPass(
    VkCommandBuffer cmd,
    const FrameContext& frame,
    const PassConfig& config
) {
    const OffscreenTargets& targets = resources_.GetOffscreenTargets();
    VkExtent2D extent = frame.swapchainExtent;
    VkRenderPass renderPass = resources_.GetColorPassRenderPass();
    VkFramebuffer framebuffer = resources_.GetColorPassFramebuffer();

    if (renderPass == VK_NULL_HANDLE) {
        logSink_.Error("recordColorPass 失败：ColorPass RenderPass 无效");
        return false;
    }
    if (framebuffer == VK_NULL_HANDLE) {
        logSink_.Error("recordColorPass 失败：ColorPass Framebuffer 无效");
        return false;
    }
    if (targets.color.image == VK_NULL_HANDLE) {
        logSink_.Error("recordColorPass 失败：OffscreenTargets color image 无效");
        return false;
    }
    if (targets.depth.image == VK_NULL_HANDLE) {
        logSink_.Error("recordColorPass 失败：OffscreenTargets depth image 无效");
        return false;
    }
    if (extent.width == 0 || extent.height == 0) {
        logSink_.Error("recordColorPass 失败：swapchainExtent 为 0");
        return false;
    }

    VkImageLayout sampledLayout = frame.offscreenInitialized
        ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
        : VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageLayout depthLayout = frame.offscreenInitialized
        ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
        : VK_IMAGE_LAYOUT_UNDEFINED;

    VkImageAspectFlags depthAspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    VkFormat depthFormat = resources_.GetDepthFormat();
    if (depthFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ||
        depthFormat == VK_FORMAT_D24_UNORM_S8_UINT) {
        depthAspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
    }

    TransitionImageLayout(
        cmd,
        targets.color.image,
        sampledLayout,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_IMAGE_ASPECT_COLOR_BIT
    );
    TransitionImageLayout(
        cmd,
        targets.depth.image,
        depthLayout,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        depthAspectMask
    );

    VkClearValue clearValues[2]{};
    clearValues[0].color.float32[0] = config.colorClearR;
    clearValues[0].color.float32[1] = config.colorClearG;
    clearValues[0].color.float32[2] = config.colorClearB;
    clearValues[0].color.float32[3] = config.colorClearA;
    clearValues[1].depthStencil.depth = 1.0f;
    clearValues[1].depthStencil.stencil = 0;

    VkRenderPassBeginInfo colorPassInfo{};
    colorPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    colorPassInfo.renderPass = renderPass;
    colorPassInfo.framebuffer = framebuffer;
    colorPassInfo.renderArea.offset = {0, 0};
    colorPassInfo.renderArea.extent = extent;
    colorPassInfo.clearValueCount = 2;
    colorPassInfo.pClearValues = clearValues;

    vkCmdBeginRenderPass(cmd, &colorPassInfo, VK_SUBPASS_CONTENTS_INLINE);

    // ========== 步骤1：读取原始重力数据（不归一化！）==========
    // 重力传感器返回的是 m/s²，范围约 [-9.8, 9.8]
    float gx = config.gravityX;
    float gy = config.gravityY;
    float gz = config.gravityZ;

    // ========== 步骤2：计算目标偏移量（参考 CircleRenderer.kt:268） ==========
    // 坐标映射：设备向右倾斜（gx>0）→ 图层向右移（+X）
    //           设备前倾（gy<0）→ 图层向上移（+Y，需要取反）
    const float maxOffsetRange = 0.5f;
    const float offsetScale = maxOffsetRange / 9.8f;  // ≈ 0.051
    float targetOffsetX = gx * offsetScale;
    float targetOffsetY = -gy * offsetScale;  // Y轴取反

    // ========== 步骤3：计算目标旋转角度（参考 RenderUtils.kt:424） ==========
    // 根据XY平面倾斜程度计算旋转角度
    float tiltMagnitude = std::sqrt(gx * gx + gy * gy);
    tiltMagnitude = std::max(0.0f, std::min(15.0f, tiltMagnitude));  // 限幅

    // 映射到角度：9.8 m/s² → 最大30度旋转
    const float maxTiltForce = 9.8f;
    const float maxRotationAngle = 30.0f;
    float targetRotationAngle = (tiltMagnitude / maxTiltForce) * maxRotationAngle;

    // ========== 步骤4：计算目标旋转轴（参考 RenderUtils.kt:389） ==========
    // 旋转轴垂直于重力方向的XY分量：(gx, gy) -> (-gy, gx)
    float targetAxisX, targetAxisY, targetAxisZ;
    float xyLength = std::sqrt(gx * gx + gy * gy);
    if (xyLength > 0.01f) {
        // 归一化垂直向量
        targetAxisX = -gy / xyLength;
        targetAxisY = -gx / xyLength;
        targetAxisZ = 0.0f;
    } else {
        // 设备平放时，默认绕Z轴旋转
        targetAxisX = 0.0f;
        targetAxisY = 0.0f;
        targetAxisZ = 1.0f;
    }

    // ========== 步骤5：平滑过渡到目标值（参考 CircleRenderer.kt:278, 300） ==========
    // smoothFactor = 1/30f 适用于 30 FPS；60 FPS 时需要调整
    // 为了保持相同的响应时间，60 FPS 时使用 1/60f 或保持 1/30f 但加快收敛
    const float smoothFactor = 1.0f / 30.0f;

    // 平滑偏移量
    smoothedOffsetX_ = smoothedOffsetX_ + (targetOffsetX - smoothedOffsetX_) * smoothFactor;
    smoothedOffsetY_ = smoothedOffsetY_ + (targetOffsetY - smoothedOffsetY_) * smoothFactor;

    // 平滑旋转角度
    smoothedRotationAngle_ = smoothedRotationAngle_ + (targetRotationAngle - smoothedRotationAngle_) * smoothFactor;

    // 平滑旋转轴（参考 CircleRenderer.kt:303）
    smoothedRotationAxisX_ = smoothedRotationAxisX_ + (targetAxisX - smoothedRotationAxisX_) * smoothFactor;
    smoothedRotationAxisY_ = smoothedRotationAxisY_ + (targetAxisY - smoothedRotationAxisY_) * smoothFactor;
    smoothedRotationAxisZ_ = smoothedRotationAxisZ_ + (targetAxisZ - smoothedRotationAxisZ_) * smoothFactor;

    // 归一化旋转轴（避免累积误差，参考 CircleRenderer.kt:307）
    float axisLength = std::sqrt(
        smoothedRotationAxisX_ * smoothedRotationAxisX_ +
        smoothedRotationAxisY_ * smoothedRotationAxisY_ +
        smoothedRotationAxisZ_ * smoothedRotationAxisZ_
    );
    if (axisLength > 0.001f) {
        smoothedRotationAxisX_ /= axisLength;
        smoothedRotationAxisY_ /= axisLength;
        smoothedRotationAxisZ_ /= axisLength;
    }

    // 构造并保存当前帧的图层渲染参数
    currentFrameParams_.frameIndex = frame.frameIndex;

    // 计算宽高比（与 GLES 保持一致）
    float aspectRatio = static_cast<float>(extent.width) / static_cast<float>(extent.height);

    // 使用正交投影矩阵（匹配 GLES 的 Matrix.orthoM）
    // 参数：left=-aspectRatio, right=aspectRatio, bottom=-1, top=1, near=0.1, far=20
    // 深度范围从 2.0 单位（简单重映射）扩大到 19.9 单位（0.1 到 20.0），避免旋转时裁剪
    currentFrameParams_.projectionMatrix = createOrthographicMatrix(aspectRatio);
    // 偏移和旋转（使用平滑后的值，每个图层会根据自己的 parallaxFactor 和 rotationFactor 缩放）
    currentFrameParams_.offsetX = smoothedOffsetX_;
    currentFrameParams_.offsetY = smoothedOffsetY_;
    currentFrameParams_.rotationAngle = smoothedRotationAngle_;
    currentFrameParams_.rotationAxis = {smoothedRotationAxisX_, smoothedRotationAxisY_, smoothedRotationAxisZ_};

    // 遍历图层，录制 Color Pass 命令
    bool allLayersSucceeded = true;
    for (BaseLayer* layer : layers_) {
        if (layer == nullptr) continue;
        if (!layer->recordColorPass(cmd, frame, currentFrameParams_)) {
            logSink_.Error("图层 recordColorPass 失败");
            allLayersSucceeded = false;
        }
    }

    vkCmdEndRenderPass(cmd);

    return allLayersSucceeded;
}

bool PassRecorder::recordBrightnessPass(
    VkCommandBuffer cmd,
    const FrameContext& frame,
    const PassConfig& config
) {
    const OffscreenTargets& targets = resources_.GetOffscreenTargets();
    VkExtent2D extent = frame.swapchainExtent;

    // 检查是否有图层需要 brightness pass
    bool hasLayerBloom = false;
    for (BaseLayer* layer : layers_) {
        if (layer != nullptr && layer->needsBrightnessPass()) {
            hasLayerBloom = true;
            break;
        }
    }

    // 有效性检查
    if (targets.brightness.image == VK_NULL_HANDLE) {
        logSink_.Error("recordBrightnessPass 失败：brightness image 无效");
        return false;
    }
    if (extent.width == 0 || extent.height == 0) {
        logSink_.Error("recordBrightnessPass 失败：swapchainExtent 为 0");
        return false;
    }

    VkImageLayout sampledLayout = frame.offscreenInitialized
        ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
        : VK_IMAGE_LAYOUT_UNDEFINED;

    VkRenderPass renderPass = resources_.GetBrightnessPassRenderPass();
    VkFramebuffer framebuffer = resources_.GetBrightnessFramebuffer();
    VkPipeline pipeline = resources_.GetBrightnessPipeline();
    VkDescriptorSet descriptorSet = resources_.GetBrightnessDescriptorSet();
    VkPipelineLayout passLayout = resources_.GetPassPipelineLayout();

    if (renderPass == VK_NULL_HANDLE || framebuffer == VK_NULL_HANDLE ||
        pipeline == VK_NULL_HANDLE || descriptorSet == VK_NULL_HANDLE ||
        passLayout == VK_NULL_HANDLE) {
        logSink_.Error("recordBrightnessPass 失败：资源句柄无效");
        return false;
    }

    // 转换 brightness target 布局
    TransitionImageLayout(
        cmd,
        targets.brightness.image,
        sampledLayout,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_IMAGE_ASPECT_COLOR_BIT
    );

    VkClearValue clearValue{};
    clearValue.color.float32[0] = 0.0f;
    clearValue.color.float32[1] = 0.0f;
    clearValue.color.float32[2] = 0.0f;
    clearValue.color.float32[3] = 1.0f;

    VkRenderPassBeginInfo passInfo{};
    passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    passInfo.renderPass = renderPass;
    passInfo.framebuffer = framebuffer;
    passInfo.renderArea.offset = {0, 0};
    passInfo.renderArea.extent = extent;
    passInfo.clearValueCount = 1;
    passInfo.pClearValues = &clearValue;

    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = static_cast<float>(extent.height);
    viewport.width = static_cast<float>(extent.width);
    viewport.height = -static_cast<float>(extent.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;

    VkRect2D scissor{};
    scissor.offset = {0, 0};
    scissor.extent = extent;

    vkCmdBeginRenderPass(cmd, &passInfo, VK_SUBPASS_CONTENTS_INLINE);

    // 1. 可选：全屏亮度提取（与 Kotlin 行为对齐时可关闭）
    if (config.enableFullscreenBloom) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(
            cmd,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            passLayout,
            0,
            1,
            &descriptorSet,
            0,
            nullptr
        );
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        vkCmdDraw(cmd, 3, 1, 0, 0);
    }

    // 2. 遍历图层，录制 Brightness Pass 命令（叠加辉光）
    // 使用在 Color Pass 中计算好的参数
    bool allLayersSucceeded = true;
    if (hasLayerBloom) {
        for (BaseLayer* layer : layers_) {
            if (layer == nullptr) continue;
            if (!layer->needsBrightnessPass()) continue;
            if (!layer->recordBrightnessPass(cmd, frame, currentFrameParams_)) {
                logSink_.Error("图层 recordBrightnessPass 失败");
                allLayersSucceeded = false;
            }
        }
    }

    vkCmdEndRenderPass(cmd);

    return allLayersSucceeded;
}

bool PassRecorder::recordBlurHPass(VkCommandBuffer cmd, const FrameContext& frame) {
    const OffscreenTargets& targets = resources_.GetOffscreenTargets();

    VkImageLayout sampledLayout = frame.offscreenInitialized
        ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
        : VK_IMAGE_LAYOUT_UNDEFINED;

    VkClearValue clearValue{};
    clearValue.color.float32[0] = 0.0f;
    clearValue.color.float32[1] = 0.0f;
    clearValue.color.float32[2] = 0.0f;
    clearValue.color.float32[3] = 1.0f;

    FullscreenPassParams params{};
    params.targetImage = targets.blurA.image;
    params.oldLayout = sampledLayout;
    params.renderPass = resources_.GetBloomPassRenderPass();
    params.framebuffer = resources_.GetBlurFramebufferA();
    params.pipeline = resources_.GetBlurPipeline();
    params.descriptorSet = resources_.GetBlurHDescriptorSet();
    params.clearValue = &clearValue;
    params.clearCount = 1;
    params.extent = frame.swapchainExtent;

    return recordFullscreenPass(cmd, params);
}

bool PassRecorder::recordBlurVPass(VkCommandBuffer cmd, const FrameContext& frame) {
    const OffscreenTargets& targets = resources_.GetOffscreenTargets();

    VkImageLayout sampledLayout = frame.offscreenInitialized
        ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
        : VK_IMAGE_LAYOUT_UNDEFINED;

    VkClearValue clearValue{};
    clearValue.color.float32[0] = 0.0f;
    clearValue.color.float32[1] = 0.0f;
    clearValue.color.float32[2] = 0.0f;
    clearValue.color.float32[3] = 1.0f;

    FullscreenPassParams params{};
    params.targetImage = targets.blurB.image;
    params.oldLayout = sampledLayout;
    params.renderPass = resources_.GetBloomPassRenderPass();
    params.framebuffer = resources_.GetBlurFramebufferB();
    params.pipeline = resources_.GetBlurPipeline();
    params.descriptorSet = resources_.GetBlurVDescriptorSet();
    params.clearValue = &clearValue;
    params.clearCount = 1;
    params.extent = frame.swapchainExtent;

    return recordFullscreenPass(cmd, params);
}

bool PassRecorder::recordCompositePass(VkCommandBuffer cmd, const FrameContext& frame) {
    const OffscreenTargets& targets = resources_.GetOffscreenTargets();

    VkImageLayout sampledLayout = frame.offscreenInitialized
        ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
        : VK_IMAGE_LAYOUT_UNDEFINED;

    VkClearValue clearValue{};
    clearValue.color.float32[0] = 0.0f;
    clearValue.color.float32[1] = 0.0f;
    clearValue.color.float32[2] = 0.0f;
    clearValue.color.float32[3] = 1.0f;

    FullscreenPassParams params{};
    params.targetImage = targets.composite.image;
    params.oldLayout = sampledLayout;
    params.renderPass = resources_.GetCompositePassRenderPass();
    params.framebuffer = resources_.GetCompositeFramebuffer();
    params.pipeline = resources_.GetCompositePipeline();
    params.descriptorSet = resources_.GetCompositeDescriptorSet();
    params.clearValue = &clearValue;
    params.clearCount = 1;
    params.extent = frame.swapchainExtent;

    return recordFullscreenPass(cmd, params);
}

bool PassRecorder::recordRainPass(VkCommandBuffer cmd, const FrameContext& frame) {
    const OffscreenTargets& targets = resources_.GetOffscreenTargets();
    VkExtent2D extent = frame.rainExtent;
    if (extent.width == 0 || extent.height == 0) {
        extent = frame.swapchainExtent;
    }

    if (targets.rain.image == VK_NULL_HANDLE) {
        logSink_.Error("recordRainPass 失败：rain image 无效");
        return false;
    }
    if (extent.width == 0 || extent.height == 0) {
        return true;
    }

    VkRenderPass renderPass = resources_.GetRainPassRenderPass();
    VkFramebuffer framebuffer = resources_.GetRainFramebuffer();

    if (renderPass == VK_NULL_HANDLE || framebuffer == VK_NULL_HANDLE) {
        logSink_.Error("recordRainPass 失败：RenderPass 或 Framebuffer 无效");
        return false;
    }

    VkImageLayout sampledLayout = frame.offscreenInitialized
        ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
        : VK_IMAGE_LAYOUT_UNDEFINED;

    TransitionImageLayout(
        cmd,
        targets.rain.image,
        sampledLayout,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_IMAGE_ASPECT_COLOR_BIT
    );

    // 雨滴法线贴图：清除为中性法线 (0.5, 0.5, 1.0) 和 mask=0
    VkClearValue clearValue{};
    clearValue.color.float32[0] = 0.5f;  // normal.x (中性)
    clearValue.color.float32[1] = 0.5f;  // normal.y (中性)
    clearValue.color.float32[2] = 1.0f;  // normal.z (向上)
    clearValue.color.float32[3] = 0.0f;  // mask (无雨滴)

    VkRenderPassBeginInfo passInfo{};
    passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    passInfo.renderPass = renderPass;
    passInfo.framebuffer = framebuffer;
    passInfo.renderArea.offset = {0, 0};
    passInfo.renderArea.extent = extent;
    passInfo.clearValueCount = 1;
    passInfo.pClearValues = &clearValue;

    vkCmdBeginRenderPass(cmd, &passInfo, VK_SUBPASS_CONTENTS_INLINE);

    bool allLayersSucceeded = true;
    for (BaseLayer* layer : layers_) {
        if (layer == nullptr) continue;
        if (!layer->needsRainPass()) continue;
        if (!layer->recordRainPass(cmd, frame)) {
            logSink_.Error("图层 recordRainPass 失败");
            allLayersSucceeded = false;
        }
    }

    vkCmdEndRenderPass(cmd);

    return allLayersSucceeded;
}

bool PassRecorder::recordPostPass(
    VkCommandBuffer cmd,
    const FrameContext& frame,
    VkFramebuffer swapchainFramebuffer,
    VkRenderPass swapchainRenderPass
) {
    VkDescriptorSet postSet = resources_.GetPostDescriptorSet();

    switch (frame.debugView) {
        case DebugView::kColor:
            postSet = resources_.GetDebugColorDescriptorSet();
            break;
        case DebugView::kBrightness:
            postSet = resources_.GetDebugBrightnessDescriptorSet();
            break;
        case DebugView::kBlur:
            postSet = resources_.GetDebugBlurDescriptorSet();
            break;
        case DebugView::kComposite:
            postSet = resources_.GetDebugCompositeDescriptorSet();
            break;
        case DebugView::kFinal:
        default:
            break;
    }

    logSink_.Debug(std::string("frame.debug.view=") +
                  DebugViewToString(frame.debugView) +
                  " target=" + DebugViewToString(frame.debugView));

    VkClearValue clearValue{};
    clearValue.color.float32[0] = 0.0f;
    clearValue.color.float32[1] = 0.0f;
    clearValue.color.float32[2] = 0.0f;
    clearValue.color.float32[3] = 1.0f;

    FullscreenPassParams params{};
    params.targetImage = VK_NULL_HANDLE;  // 直接渲染到 swapchain
    params.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    params.renderPass = swapchainRenderPass;
    params.framebuffer = swapchainFramebuffer;
    params.pipeline = resources_.GetPostPipeline();
    params.descriptorSet = postSet;
    params.clearValue = &clearValue;
    params.clearCount = 1;
    params.extent = frame.swapchainExtent;

    return recordFullscreenPass(cmd, params);
}

}  // namespace render_core
