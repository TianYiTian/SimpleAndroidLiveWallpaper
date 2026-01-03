#pragma once

#include <cstdint>

#include <vulkan/vulkan.h>

#include "render_core/debug_view.h"

namespace render_core {

/**
 * 帧上下文结构。
 * 封装单帧渲染所需的动态状态，由平台层在每帧开始时构建并传入 render_core。
 */
struct FrameContext {
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    VkExtent2D swapchainExtent{};
    VkExtent2D rainExtent{};
    uint32_t imageIndex = 0;
    /**
     * 帧内资源索引，用于多帧资源轮转。
     * 当前设计：与 imageIndex 保持一致（maxFramesInFlight = swapchainImages.size()）
     */
    uint32_t frameIndex = 0;
    bool offscreenInitialized = false;
    DebugView debugView = DebugView::kFinal;
};

/**
 * Pass 配置结构。
 * 封装 Pass 录制的可配置参数（如清屏颜色等）。
 */
struct PassConfig {
    // Color Pass 清屏颜色 (RGBA)
    float colorClearR = 0.08f;
    float colorClearG = 0.12f;
    float colorClearB = 0.18f;
    float colorClearA = 1.0f;

    // 是否启用全屏亮度提取（关闭时仅保留图层 Brightness Pass）
    bool enableFullscreenBloom = false;

    // 重力传感器数据（由平台层传入）
    float gravityX = 0.0f;
    float gravityY = 0.0f;
    float gravityZ = 1.0f;
};

}  // namespace render_core
