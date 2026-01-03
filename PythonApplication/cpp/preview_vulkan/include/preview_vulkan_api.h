#pragma once

#include <cstddef>
#include <cstdint>

#if defined(_WIN32)
    #if defined(PREVIEW_VULKAN_EXPORTS)
        #define PREVIEW_VULKAN_API __declspec(dllexport)
    #else
        #define PREVIEW_VULKAN_API __declspec(dllimport)
    #endif
#else
    #define PREVIEW_VULKAN_API
#endif

extern "C" {

/**
 * 获取最近一次错误描述（UTF-8）。
 *
 * 注意：返回的指针在下一次调用前保持有效。
 */
PREVIEW_VULKAN_API const char* preview_get_last_error();

/**
 * 创建 Vulkan 预览窗口。
 *
 * Args:
 *     width: 初始宽度（像素）。
 *     height: 初始高度（像素）。
 *
 * Returns:
 *     句柄指针，失败返回 nullptr。
 */
PREVIEW_VULKAN_API void* preview_create(int width, int height);

/**
 * 销毁预览窗口并释放资源。
 */
PREVIEW_VULKAN_API void preview_destroy(void* handle);

/**
 * 设置预览窗口可见性。
 */
PREVIEW_VULKAN_API void preview_set_visible(void* handle, bool visible);

/**
 * 设置预览窗口几何信息（像素）。
 */
PREVIEW_VULKAN_API void preview_set_geometry(void* handle, int x, int y, int width, int height);

/**
 * 设置配置（JSON 字符串）。
 */
PREVIEW_VULKAN_API void preview_set_config_json(void* handle, const char* json);

/**
 * Bitmap 图层配置（与 render_core::BitmapLayerConfig 对齐）。
 */
struct PreviewBitmapLayerConfig {
    int texture_id = 0;
    float left = -1.0f;
    float right = 1.0f;
    float bottom = -1.0f;
    float top = 1.0f;
    float baseZ = -1.0f;
    float parallaxFactor = 0.0f;
    float rotationFactor = 0.0f;
    int enableEdgeGlow = 0;
    int edgeMode = 0;
    float edgeThreshold = 0.1f;
    float edgeGlowIntensity = 1.0f;
    int highlightFrame = 0;
    float frameWidth = 0.02f;
    float frameColorR = 1.0f;
    float frameColorG = 1.0f;
    float frameColorB = 1.0f;
    float frameGlowIntensity = 1.5f;
    int frameOutside = 0;
};

/**
 * 设置 Bitmap 图层数组。
 */
PREVIEW_VULKAN_API void preview_set_bitmap_layers(
    void* handle,
    const PreviewBitmapLayerConfig* layers,
    int count
);

/**
 * 图层类型。
 */
enum PreviewLayerType {
    PREVIEW_LAYER_BITMAP = 0,
    PREVIEW_LAYER_LIGHTNING = 1,
    PREVIEW_LAYER_RAIN = 2,
};

/**
 * 通用图层配置（用于 set_layers）。
 */
struct PreviewLayerConfig {
    int type = PREVIEW_LAYER_BITMAP;

    // Bitmap 公共参数
    int texture_id = 0;
    float left = -1.0f;
    float right = 1.0f;
    float bottom = -1.0f;
    float top = 1.0f;
    float baseZ = -1.0f;
    float parallaxFactor = 0.0f;
    float rotationFactor = 0.0f;
    int enableEdgeGlow = 0;
    int edgeMode = 0;
    float edgeThreshold = 0.1f;
    float edgeGlowIntensity = 1.0f;
    int highlightFrame = 0;
    float frameWidth = 0.02f;
    float frameColorR = 1.0f;
    float frameColorG = 1.0f;
    float frameColorB = 1.0f;
    float frameGlowIntensity = 1.5f;
    int frameOutside = 0;

    // Lightning 参数
    int intensity = 2;
    float frequency = 2.0f;
    float trunkWidth = 0.012f;
    float branchProbability = 0.4f;
    float lightningColorR = 0.7f;
    float lightningColorG = 0.9f;
    float lightningColorB = 1.0f;
    float glowIntensity = 3.0f;
    float turbulenceStrength = 0.2f;
    float branchWidthScale = 0.5f;
    float glowColorR = 1.0f;
    float glowColorG = 1.0f;
    float glowColorB = 1.0f;
    float trunkLengthScale = 0.8f;

    // Rain 参数
    int maxDrops = 48;
    float radiusMinPx = 12.0f;
    float radiusMaxPx = 28.0f;
    float speedMinPx = 120.0f;
    float speedMaxPx = 320.0f;
    float edgeSoftness = 0.5f;
    float renderScale = 1.0f;
    float stretch = 1.6f;
    float tailAlpha = 0.25f;
};

/**
 * 设置图层数组（混合类型，顺序即渲染顺序）。
 */
PREVIEW_VULKAN_API void preview_set_layers(
    void* handle,
    const PreviewLayerConfig* layers,
    int count
);

/**
 * 在主线程中泵 SDL 事件（macOS 必须主线程调用）。
 *
 * 说明：
 *     - 建议由 Qt 定时器周期调用（例如 16ms）。
 *     - 该函数会处理窗口关闭/尺寸变化等事件。
 */
PREVIEW_VULKAN_API void preview_pump_events(void* handle);

/**
 * 更新纹理像素（RGBA）。
 */
PREVIEW_VULKAN_API void preview_update_texture_rgba(
    void* handle,
    int texture_id,
    const void* data,
    int width,
    int height,
    int stride
);

/**
 * 请求渲染下一帧（按需刷新）。
 */
PREVIEW_VULKAN_API void preview_request_update(void* handle);

}
