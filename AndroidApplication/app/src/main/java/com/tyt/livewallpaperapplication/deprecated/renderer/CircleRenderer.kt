package com.tyt.livewallpaperapplication.deprecated.renderer

import android.opengl.GLES32
import android.opengl.GLSurfaceView
import android.util.Log
import com.tyt.livewallpaperapplication.GravitySensorManager
import com.tyt.livewallpaperapplication.deprecated.layer.BaseLayer
import com.tyt.livewallpaperapplication.deprecated.layer.LightningLayer
import com.tyt.livewallpaperapplication.deprecated.layer.ParticleLayer
import com.tyt.livewallpaperapplication.deprecated.layer.RainLayer
import com.tyt.livewallpaperapplication.deprecated.utils.RenderUtils
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

/**
 * 视差状态数据
 * 封装从传感器计算出的视差偏移量
 *
 * @param offsetX X轴偏移量
 * @param offsetY Y轴偏移量
 */
data class ParallaxState(
    val offsetX: Float,
    val offsetY: Float,
)

/**
 * 通用图层渲染器
 * 管理多个图层的渲染流程，支持视差效果
 * 支持自动Z深度排序和类型批量渲染优化
 *
 * @param gravitySensorManager 重力传感器管理器
 * @param layers 要渲染的图层列表（可以任意顺序，会自动排序）
 */
class CircleRenderer(
    private val gravitySensorManager: GravitySensorManager,
    private val layers: List<BaseLayer>,
) : GLSurfaceView.Renderer {

    private var screenWidth: Float = 0f
    private var screenHeight: Float = 0f

    // 辉光渲染器
    private var bloomRenderer: BloomRenderer? = null

    // 后处理渲染器（负责折射/屏幕级合成）
    private var postRenderer: PostRenderer? = null

    // 投影矩阵（OpenGL列主序）
    private val projectionMatrix = FloatArray(16)

    // 视差偏移参数
    private val maxOffsetRange = 0.5f      // 基础最大偏移范围
    private var currentOffsetX = 0f        // 当前X轴偏移（平滑后）
    private var currentOffsetY = 0f        // 当前Y轴偏移（平滑后）
    private val smoothFactor = 1/30f        // 平滑过渡系数

    // 旋转状态参数
    private var currentRotationAngle = 0f        // 当前旋转角度（平滑后）
    private var currentRotationAxis = floatArrayOf(0f, 0f, 1f)  // 当前旋转轴
    private val rotationSmoothFactor = 1/30f     // 旋转平滑过渡系数

    // 按Z深度排序后的图层列表（从远到近）
    // 初始化时按 baseZ 排序（从远到近: baseZ 从小到大）
    // baseZ为负值，越小越远（-5.0 < -2.5）
    private val sortedLayers: List<BaseLayer> = layers.sortedBy { it.baseZ }

    // 粒子图层（单独处理以便更新物理）
    private val particleLayers: List<ParticleLayer> = sortedLayers.filterIsInstance<ParticleLayer>()

    // 闪电图层（单独处理以便更新闪电生成）
    private val lightningLayers: List<LightningLayer> = sortedLayers.filterIsInstance<LightningLayer>()

    // 图层初始化标志（确保只初始化一次）
    private var layersInitialized = false

    // 默认 FBO 日志标志（仅打印一次）
    private var defaultFBOLogged = false

    // 系统分配的默认帧缓冲 ID（在 WallpaperService 中不是 0）
    private var systemDefaultFBO: Int = 0

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        // 说明：
        // - WallpaperService 可能在同一 Renderer 实例生命周期中多次创建/销毁 Surface。
        // - 每次 onSurfaceCreated 都对应一个新的 EGLContext（见 GLWallpaperService.GLThread.initGL）。
        // - 因此需要重置图层初始化标记，确保 onSurfaceChanged 会在新 EGLContext 中重新创建所有 GL 资源。
        layersInitialized = false
        defaultFBOLogged = false

        // 设置背景颜色为黑色
        GLES32.glClearColor(0.0f, 0.0f, 0.0f, 1.0f)

        // 启用深度测试（用于处理多个图层的前后关系）
        GLES32.glEnable(GLES32.GL_DEPTH_TEST)
        GLES32.glDepthFunc(GLES32.GL_LESS)

        // 启用深度写入，正确处理图层前后关系
        GLES32.glDepthMask(true)

        // 启用混合模式以支持透明度
        GLES32.glEnable(GLES32.GL_BLEND)
        // 预乘Alpha混合：源颜色直接相加，目标颜色使用 1-源 alpha
        GLES32.glBlendFunc(GLES32.GL_ONE, GLES32.GL_ONE_MINUS_SRC_ALPHA)

        // 不在这里初始化图层，等到 onSurfaceChanged 有正确尺寸时再初始化

        // 初始化正交投影矩阵（使用1.0作为临时宽高比）
        RenderUtils.createOrthographicMatrix(1.0f).copyInto(projectionMatrix)
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        // 在任何 FBO 操作之前，保存系统分配的默认帧缓冲 ID
        // 在 WallpaperService 中，这个值不是 0
        val defaultFBOs = IntArray(1)
        GLES32.glGetIntegerv(GLES32.GL_FRAMEBUFFER_BINDING, defaultFBOs, 0)
        systemDefaultFBO = defaultFBOs[0]
        Log.i("CircleRenderer", "系统默认帧缓冲 ID: $systemDefaultFBO")

        // 设置视口
        GLES32.glViewport(0, 0, width, height)
        screenWidth = width.toFloat()
        screenHeight = height.toFloat()

        // 根据实际屏幕比例重新计算正交投影矩阵
        val aspectRatio = screenWidth / screenHeight
        RenderUtils.createOrthographicMatrix(aspectRatio).copyInto(projectionMatrix)

        // 首次 onSurfaceChanged 时初始化图层（此时有正确的宽高比）
        if (!layersInitialized) {
            Log.i("CircleRenderer", "初始化图层，宽高比: $aspectRatio")
            layers.forEach { it.initialize() }
            layersInitialized = true
        }

        // 设置所有图层的宽高比
        for (layer in sortedLayers) {
            layer.setAspectRatio(aspectRatio)
        }

        // 初始化辉光渲染器（增强扩散效果）
        bloomRenderer?.release()
        bloomRenderer = BloomRenderer(
            brightThreshold = 0.3f,     // 亮度阈值0.3
            blurIterations = 4         // 模糊迭代10次（增强扩散范围）
        )
        bloomRenderer?.initialize(width, height)

        Log.i("BloomRenderer", "辉光效果已启用")

        // 初始化后处理渲染器（折射/最终合成）
        postRenderer?.release()
        postRenderer = PostRenderer()
        postRenderer?.initialize(width, height)
        // 默认增强折射与高光，让雨滴更明显
        postRenderer?.setRefractionStrength(2.5f)
        postRenderer?.setRainHighlightStrength(0.12f)

        // BloomRenderer 和 PostRenderer 初始化后，恢复系统默认帧缓冲
        // 这是因为 BloomRenderer.createFramebuffers() 会绑定 FBO 0，
        // 在 WallpaperService 中这会导致后续渲染出错
        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, systemDefaultFBO)

        // 通知需要像素尺寸的图层
        for (layer in sortedLayers) {
            layer.onSurfaceSizeChanged(width, height)
        }
    }

    override fun onDrawFrame(gl: GL10?) {
        // 使用 onSurfaceChanged 中保存的系统默认帧缓冲 ID
        // 传递给 PostRenderer 用于最终输出
        postRenderer?.setDefaultFramebuffer(systemDefaultFBO)

        // 仅在第一次打印默认 FBO ID（用于验证预览和壁纸模式的差异）
        if (!defaultFBOLogged) {
            Log.i("CircleRenderer", "默认帧缓冲 ID: $systemDefaultFBO")
            defaultFBOLogged = true
        }

        // 清除颜色和深度缓冲区
        GLES32.glClear(GLES32.GL_COLOR_BUFFER_BIT or GLES32.GL_DEPTH_BUFFER_BIT)

        // 确保传感器已注册（冗余保护，防止壁纸模式下 onVisibilityChanged 延迟）
        if (!gravitySensorManager.isRegistered) {
            Log.w("CircleRenderer", "传感器未注册，尝试注册...")
            gravitySensorManager.register()
        }

        // 从传感器管理器获取重力数据并更新视差偏移量和旋转状态
        val gravity = gravitySensorManager.getGravity()
        updateParallaxOffset(gravity)
        updateRotationState(gravity)

        // 更新粒子物理
        particleLayers.forEach { it.updateParticles(gravity) }

        // 更新闪电生成
        lightningLayers.forEach { it.updateLightning() }

        if (bloomRenderer != null) {
            // ==================== Pass 1: 颜色渲染 ====================
            bloomRenderer?.beginColorPass()

            // 渲染所有图层的颜色Pass
            for (layer in sortedLayers) {
                layer.drawColorPass(
                    projectionMatrix,
                    currentOffsetX, currentOffsetY,
                    currentRotationAngle, currentRotationAxis
                )
            }

            // ==================== Pass 2: 亮度渲染 ====================
            bloomRenderer?.beginBrightnessPass()

            // 仅渲染需要亮度Pass的图层（通过 needsBrightnessPass 标志优化）
            for (layer in sortedLayers) {
                if (layer.needsBrightnessPass) {
                    layer.drawBrightnessPass(
                        projectionMatrix,
                        currentOffsetX, currentOffsetY,
                        currentRotationAngle, currentRotationAxis
                    )
                }
            }

            // ==================== Pass 3-5: 模糊和合成 ====================
            bloomRenderer?.endSceneAndBlurOnly()

            // ==================== Pass 6: 后期折射/合成 ====================
            val colorTexture = bloomRenderer!!.getColorTexture()
            val bloomTexture = bloomRenderer!!.getBloomTexture()
            var rainTexture = 0

            postRenderer?.beginPostPass()

            for (layer in sortedLayers) {
                if (layer.needsPostPass && postRenderer != null) {
                    layer.drawPostPass(postRenderer!!)
                    if (layer is RainLayer) {
                        rainTexture = layer.getRainTexture()
                    }
                }
            }

            postRenderer?.endPostPassAndScene(colorTexture, bloomTexture, rainTexture)
        }
    }

    /**
     * 根据重力数据更新视差偏移量
     *
     * 物理映射：
     * - 设备向右倾斜（gravity[0] > 0）→ 圆形向右移动（+X）
     * - 设备向左倾斜（gravity[0] < 0）→ 圆形向左移动（-X）
     * - 设备前倾（gravity[1] < 0）→ 圆形向上移动（+Y）
     * - 设备后倾（gravity[1] > 0）→ 圆形向下移动（-Y）
     *
     * 坐标系说明：
     * - 重力传感器X轴：从左到右为正（右倾时 gravity[0] > 0）
     * - 重力传感器Y轴：从下到上为正（前倾时 gravity[1] < 0，因为重力向下）
     * - OpenGL Y轴：从下到上为正
     * - 因此Y轴需要取反：前倾（gravity[1]负）→ 向上移动（offsetY正）
     *
     * @param gravity 重力向量 [x, y, z]，单位 m/s²，范围约 [-9.8, 9.8]
     */
    private fun updateParallaxOffset(gravity: FloatArray) {
        // 计算目标偏移量
        // gravity范围 [-9.8, 9.8] m/s² → offset范围 [-0.5, 0.5]
        val offsetScale = maxOffsetRange / 9.8f  // ≈ 0.051

        val targetOffsetX = gravity[0] * offsetScale
        val targetOffsetY = -gravity[1] * offsetScale  // Y轴取反

        // 使用指数移动平均实现平滑过渡
        // smoothFactor = 0.2：每帧向目标值移动20%的距离
        currentOffsetX += (targetOffsetX - currentOffsetX) * smoothFactor
        currentOffsetY += (targetOffsetY - currentOffsetY) * smoothFactor
    }

    /**
     * 根据重力数据更新旋转状态
     *
     * 计算旋转角度和旋转轴,并使用平滑过渡避免视觉跳跃
     *
     * 旋转原理:
     * - 旋转轴垂直于重力方向,在XY平面内
     * - 旋转角度与设备倾斜程度成正比
     * - 各图层会根据自己的rotationFactor应用不同的旋转幅度
     *
     * @param gravity 重力向量 [x, y, z],单位 m/s²
     */
    private fun updateRotationState(gravity: FloatArray) {
        // 计算目标旋转角度和轴
        val targetAngle = RenderUtils.calculateRotationAngle(gravity, 1.0f)
        val targetAxis = RenderUtils.calculateRotationAxis(gravity)

        // 平滑过渡旋转角度
        currentRotationAngle += (targetAngle - currentRotationAngle) * rotationSmoothFactor

        // 平滑过渡旋转轴(避免轴突变导致的视觉跳跃)
        currentRotationAxis[0] += (targetAxis[0] - currentRotationAxis[0]) * rotationSmoothFactor
        currentRotationAxis[1] += (targetAxis[1] - currentRotationAxis[1]) * rotationSmoothFactor
        currentRotationAxis[2] += (targetAxis[2] - currentRotationAxis[2]) * rotationSmoothFactor

        // 归一化旋转轴(避免累积误差)
        val axisLength = Math.sqrt(
            (currentRotationAxis[0] * currentRotationAxis[0] +
             currentRotationAxis[1] * currentRotationAxis[1] +
             currentRotationAxis[2] * currentRotationAxis[2]).toDouble()
        ).toFloat()

        if (axisLength > 0.001f) {
            currentRotationAxis[0] /= axisLength
            currentRotationAxis[1] /= axisLength
            currentRotationAxis[2] /= axisLength
        }
    }
}
