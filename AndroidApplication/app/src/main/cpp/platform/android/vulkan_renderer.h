#pragma once

#include <jni.h>

#include <string>

namespace vulkan_shell {

/**
 * 获取最近一次能力摘要。
 */
const std::string& GetLastCapabilitySummary();

/**
 * 获取最近一次裁剪摘要。
 */
const std::string& GetLastClampSummary();

/**
 * 获取最近一次失败原因。
 */
const std::string& GetLastFailureReason();

/**
 * 记录 Vulkan 侧日志。
 */
void LogInfo(const std::string& message);
void LogWarn(const std::string& message);
void LogError(const std::string& message);

class VulkanRenderer;

/**
 * Vulkan 渲染器生命周期封装（Android 平台）。
 */
VulkanRenderer* CreateRenderer();
void DestroyRenderer(VulkanRenderer* renderer);
bool InitializeRenderer(VulkanRenderer* renderer, JNIEnv* env, jobject surfaceObject, int width, int height);
void ResizeRenderer(VulkanRenderer* renderer, int width, int height);
int DrawFrameRenderer(VulkanRenderer* renderer);
void SetDebugViewRenderer(VulkanRenderer* renderer, int mode);
void SetFullscreenBloomEnabledRenderer(VulkanRenderer* renderer, bool enabled);

/**
 * 图层配置接口。
 *
 * 线程要求：必须在渲染线程调用，避免与 drawFrame 并发。
 * - clearLayers 和 addRainLayer 只修改待提交配置
 * - commitLayers 标记重建请求，实际重建将在下一帧安全点执行
 */
void ClearLayersRenderer(VulkanRenderer* renderer);
void AddRainLayerRenderer(
    VulkanRenderer* renderer,
    int maxDrops,
    float radiusMinPx,
    float radiusMaxPx,
    float speedMinPx,
    float speedMaxPx,
    float edgeSoftness,
    float stretch,
    float tailAlpha,
    float renderScale,
    float baseZ
);
void AddLightningLayerRenderer(
    VulkanRenderer* renderer,
    float baseZ,
    int intensity,
    float frequency,
    float trunkWidth,
    float branchProbability,
    float lightningColorR,
    float lightningColorG,
    float lightningColorB,
    float glowIntensity,
    float turbulenceStrength,
    float branchWidthScale,
    float glowColorR,
    float glowColorG,
    float glowColorB,
    float trunkLengthScale
);
void AddBitmapLayerRenderer(
    VulkanRenderer* renderer,
    const uint8_t* rgbaData,
    size_t dataLen,
    int width,
    int height,
    float left,
    float right,
    float bottom,
    float top,
    float baseZ,
    float parallaxFactor,
    float rotationFactor,
    bool enableEdgeGlow,
    int edgeMode,
    float edgeThreshold,
    float edgeGlowIntensity,
    bool highlightFrame,
    float frameWidth,
    float frameColorR,
    float frameColorG,
    float frameColorB,
    float frameGlowIntensity,
    bool frameOutside
);
void CommitLayersRenderer(VulkanRenderer* renderer);
void UpdateGravityRenderer(VulkanRenderer* renderer, float gx, float gy, float gz);

}  // namespace vulkan_shell
