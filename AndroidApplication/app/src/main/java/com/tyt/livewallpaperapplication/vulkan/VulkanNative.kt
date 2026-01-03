package com.tyt.livewallpaperapplication.vulkan

import android.view.Surface

/**
 * Vulkan Native 桥接层（阶段1）。
 *
 * 说明：
 * - Kotlin/Java 侧不直接操作 Vulkan API，所有 Vulkan 初始化与绘制均在 native(C++) 中完成。
 * - 这里仅提供 JNI 接口与 so 加载，便于 Android 壳层（WallpaperService）驱动帧循环。
 */
object VulkanNative {

    private const val TAG = "VulkanNative"

    init {
        try {
            System.loadLibrary("vulkan_shell")
        } catch (t: Throwable) {
            android.util.Log.e(TAG, "加载 native 库失败：vulkan_shell", t)
        }
    }

    /**
     * 获取 native 侧版本字符串，用于快速确认 so 是否已成功加载。
     */
    external fun nativeGetNativeVersion(): String

    /**
     * 获取最近一次能力探测摘要（用于调试/展示）。
     */
    external fun nativeGetLastCapabilitySummary(): String

    /**
     * 获取最近一次裁剪摘要（用于调试/展示）。
     */
    external fun nativeGetLastClampSummary(): String

    /**
     * 获取最近一次失败原因（用于调试/展示）。
     */
    external fun nativeGetLastFailureReason(): String

    /**
     * 创建并初始化 Vulkan 渲染器实例。
     *
     * @return 返回 native 侧句柄（0 表示失败）。
     */
    external fun nativeCreate(surface: Surface, width: Int, height: Int): Long

    /**
     * 通知 native 侧进行 swapchain 重建（尺寸变化）。
     */
    external fun nativeResize(handle: Long, width: Int, height: Int)

    /**
     * DebugView 模式定义（与 native 保持一致）。
     */
    const val DEBUG_VIEW_FINAL = 0
    const val DEBUG_VIEW_COLOR = 1
    const val DEBUG_VIEW_BRIGHTNESS = 2
    const val DEBUG_VIEW_BLUR = 3
    const val DEBUG_VIEW_COMPOSITE = 4

    /**
     * 设置调试视图，用于显示中间附件输出。
     */
    external fun nativeSetDebugView(handle: Long, mode: Int)

    /**
     * 是否启用全屏 Bloom 亮度提取（关闭时仅保留图层 Brightness Pass）。
     */
    external fun nativeSetFullscreenBloomEnabled(handle: Long, enabled: Boolean)

    /**
     * 更新重力传感器数据。
     *
     * @param handle native 侧句柄
     * @param gx X 轴重力分量（m/s²）
     * @param gy Y 轴重力分量（m/s²）
     * @param gz Z 轴重力分量（m/s²）
     */
    external fun nativeUpdateGravity(handle: Long, gx: Float, gy: Float, gz: Float)

    /**
     * 绘制一帧并 present。
     *
     * @return VkResult 的 int 值（0 表示 VK_SUCCESS，非 0 表示失败或需要重建等情况）。
     */
    external fun nativeDrawFrame(handle: Long): Int

    /**
     * 销毁并释放 native 侧资源。
     */
    external fun nativeDestroy(handle: Long)

    /**
     * 清空待提交的图层配置。
     *
     * 线程要求：必须在渲染线程调用，避免与 drawFrame 并发。
     */
    external fun nativeClearLayers(handle: Long)

    /**
     * 添加雨滴图层配置（需在 nativeCommitLayers 前调用）。
     *
     * 线程要求：必须在渲染线程调用，避免与 drawFrame 并发。
     */
    external fun nativeAddRainLayer(
        handle: Long,
        maxDrops: Int,
        radiusMinPx: Float,
        radiusMaxPx: Float,
        speedMinPx: Float,
        speedMaxPx: Float,
        edgeSoftness: Float,
        stretch: Float,
        tailAlpha: Float,
        renderScale: Float,
        baseZ: Float
    )

    /**
     * 添加闪电图层配置（需在 nativeCommitLayers 前调用）。
     *
     * 线程要求：必须在渲染线程调用，避免与 drawFrame 并发。
     */
    external fun nativeAddLightningLayer(
        handle: Long,
        baseZ: Float,
        intensity: Int,
        frequency: Float,
        trunkWidth: Float,
        branchProbability: Float,
        lightningColorR: Float,
        lightningColorG: Float,
        lightningColorB: Float,
        glowIntensity: Float,
        turbulenceStrength: Float,
        branchWidthScale: Float,
        glowColorR: Float,
        glowColorG: Float,
        glowColorB: Float,
        trunkLengthScale: Float
    )

    /**
     * 添加位图图层配置（需在 nativeCommitLayers 前调用）。
     *
     * @param rgbaData RGBA 像素数据（width * height * 4 字节）
     * @param width 图片宽度
     * @param height 图片高度
     * @param left 左边界 NDC 坐标
     * @param right 右边界 NDC 坐标
     * @param bottom 下边界 NDC 坐标
     * @param top 上边界 NDC 坐标
     * @param baseZ Z 轴深度
     * @param parallaxFactor 视差因子
     * @param rotationFactor 旋转因子
     * @param enableEdgeGlow 是否启用边缘发光
     * @param edgeMode 边缘模式（0=Simple, 1=Detailed）
     * @param edgeThreshold 边缘检测阈值
     * @param edgeGlowIntensity 边缘发光强度
     * @param highlightFrame 是否高亮边框
     * @param frameWidth 边框宽度
     * @param frameColorR 边框颜色 R
     * @param frameColorG 边框颜色 G
     * @param frameColorB 边框颜色 B
     * @param frameGlowIntensity 边框发光强度
     * @param frameOutside 边框是否在外侧
     *
     * 线程要求：必须在渲染线程调用，避免与 drawFrame 并发。
     */
    external fun nativeAddBitmapLayer(
        handle: Long,
        rgbaData: ByteArray,
        width: Int,
        height: Int,
        left: Float,
        right: Float,
        bottom: Float,
        top: Float,
        baseZ: Float,
        parallaxFactor: Float,
        rotationFactor: Float,
        enableEdgeGlow: Boolean,
        edgeMode: Int,
        edgeThreshold: Float,
        edgeGlowIntensity: Float,
        highlightFrame: Boolean,
        frameWidth: Float,
        frameColorR: Float,
        frameColorG: Float,
        frameColorB: Float,
        frameGlowIntensity: Float,
        frameOutside: Boolean
    )

    /**
     * 提交图层配置并在 native 侧创建/重建图层。
     *
     * 线程要求：必须在渲染线程调用，重建将在下一帧安全点执行。
     */
    external fun nativeCommitLayers(handle: Long)
}
