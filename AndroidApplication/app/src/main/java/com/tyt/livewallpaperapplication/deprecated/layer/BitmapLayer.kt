package com.tyt.livewallpaperapplication.deprecated.layer

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.opengl.GLES32
import android.opengl.GLUtils
import android.util.Log
import com.tyt.livewallpaperapplication.deprecated.utils.GlContextUtils
import com.tyt.livewallpaperapplication.deprecated.utils.RenderUtils
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.FloatBuffer
import java.util.concurrent.atomic.AtomicInteger

/**
 * 边缘提取模式
 */
enum class EdgeMode {
    SIMPLE,   // 简单模式:只提取最外轮廓(Alpha边界检测)
    DETAILED  // 详细模式:提取所有明显线条(Sobel边缘检测)
}

/**
 * 位图来源
 * 支持直接传入 Bitmap 对象或从 Assets 延迟加载
 */
sealed class BitmapSource {
    /** 直接提供 Bitmap 对象 */
    data class FromBitmap(val bitmap: Bitmap) : BitmapSource()
    /** 从 Assets 延迟加载（在 GL 线程中执行） */
    data class FromAsset(val context: Context, val assetPath: String) : BitmapSource()
}

/**
 * 位图图层
 * 用于在指定的矩形区域内绘制位图纹理
 * 坐标系范围：left到right是[-1,1]，bottom到top是[-1,1]
 *
 * @param bitmapSource 位图来源（可以是 Bitmap 对象或 Assets 路径）
 * @param top 矩形上边界（-1.0 到 1.0）
 * @param bottom 矩形下边界（-1.0 到 1.0）
 * @param left 矩形左边界（-1.0 到 1.0）
 * @param right 矩形右边界（-1.0 到 1.0）
 * @param baseZ Z轴深度位置（负值表示离相机的距离）
 * @param parallaxFactor 视差移动系数（越大移动越快）
 * @param rotationFactor 旋转响应系数（0.0=不旋转, 1.0=标准旋转, 2.0=夸张旋转）
 * @param enableEdgeGlow 是否启用边缘辉光
 * @param edgeMode 边缘提取模式（SIMPLE=简单模式，DETAILED=详细模式）
 * @param edgeThreshold 边缘检测阈值（0.0-1.0）
 * @param edgeGlowIntensity 边缘辉光强度（0.0-2.0）
 * @param highlightFrame 是否显示高亮边框
 * @param frameWidth 边框宽度（纹理坐标空间，0.0-0.5）
 * @param frameColor 边框颜色 RGB（默认白色）
 * @param frameGlowIntensity 边框发光强度（默认1.5）
 * @param frameOutside 边框是否画到外部（屏幕外），旋转时露出
 */
class BitmapLayer(
    private val bitmapSource: BitmapSource,
    val bottom: Float,
    val top: Float,
    val left: Float,
    val right: Float,
    baseZ: Float,
    parallaxFactor: Float,
    rotationFactor: Float = 0.0f,
    val enableEdgeGlow: Boolean = false,
    val edgeMode: EdgeMode = EdgeMode.DETAILED,
    val edgeThreshold: Float = 0.1f,
    val edgeGlowIntensity: Float = 1.0f,
    val highlightFrame: Boolean = false,
    val frameWidth: Float = 0.02f,
    val frameColor: FloatArray = floatArrayOf(1f, 1f, 1f),
    val frameGlowIntensity: Float = 1.5f,
    val frameOutside: Boolean = false
) : BaseLayer(baseZ, parallaxFactor, rotationFactor, LayerType.BITMAP) {

    // ==================== 共享资源 ====================
    companion object {
        /**
         * 注意：Wallpaper 预览与设为壁纸时可能会同时存在两个 Engine，
         * 且每个 Engine 都有自己的 EGLContext/GL 线程。
         *
         * 如果把 shader program/uniform location 缓存在全局 companion object，
         * 会导致在另一个 EGLContext 中复用到“同名但属于不同上下文”的 programId/handle，
         * 进而出现“投影矩阵变化但图层不跟随”的现象（uniform 更新实际没有作用/更新到错误的 program）。
         *
         * 这里改为"每个 GL 线程一份共享资源"（ThreadLocal），避免跨上下文污染。
         */
        private data class ColorProgramResources(
            val program: Int,
            val modelMatrixHandle: Int,
            val projectionMatrixHandle: Int,
            val textureHandle: Int,
            val compensationXHandle: Int,
            val compensationYHandle: Int,
            val highlightFrameHandle: Int,
            val frameWidthHandle: Int,
            val frameOutsideHandle: Int
            // 注意：frameColor 和 frameGlowIntensity 已移到 BrightnessPass 的 FrameProgramResources
        )

        private data class EdgeProgramResources(
            val program: Int,
            val modelMatrixHandle: Int,
            val projectionMatrixHandle: Int,
            val textureHandle: Int,
            val thresholdHandle: Int,
            val glowIntensityHandle: Int,
            val compensationXHandle: Int,
            val compensationYHandle: Int,
            val highlightFrameHandle: Int,    // 是否启用边框
            val frameWidthHandle: Int,        // 边框宽度
            val frameOutsideHandle: Int       // 边框是否在外部
        )

        // 边框着色器资源（用于 BrightnessPass 绘制边框发光）
        private data class FrameProgramResources(
            val program: Int,
            val modelMatrixHandle: Int,
            val projectionMatrixHandle: Int,
            val compensationXHandle: Int,
            val compensationYHandle: Int,
            val texFrameWidthHandle: Int,
            val frameColorHandle: Int,
            val frameGlowIntensityHandle: Int,
            val frameOutsideHandle: Int  // 边框是否在外部（内部/外部模式切换）
        )

        private data class SharedResources(
            val eglContextHandle: Long,
            val color: ColorProgramResources,
            val simpleEdge: EdgeProgramResources,
            val detailedEdge: EdgeProgramResources,
            val frame: FrameProgramResources  // 边框发光着色器
        ) {
            fun release() {
                GLES32.glDeleteProgram(color.program)
                GLES32.glDeleteProgram(simpleEdge.program)
                GLES32.glDeleteProgram(detailedEdge.program)
                GLES32.glDeleteProgram(frame.program)
            }
        }

        private val sharedResources = ThreadLocal<SharedResources?>()

        // 仅用于调试定位：当前进程创建过多少次“每线程共享资源”
        private val sharedInitCount = AtomicInteger(0)

        // 固定 attribute location，保证 VAO 与所有 program 一致
        private const val POSITION_ATTR_LOCATION = 0
        private const val TEXCOORD_ATTR_LOCATION = 1

        // 顶点着色器代码（简化版，支持透视和正交投影切换）
        private val VERTEX_SHADER_CODE = """
            #version 320 es

            layout(location = 0) in vec4 vPosition;
            layout(location = 1) in vec2 vTexCoord;
            uniform mat4 uModelMatrix;
            uniform mat4 uProjectionMatrix;
            uniform float uCompensationX;      // X 方向补偿（透视/正交模式下值不同）
            uniform float uCompensationY;      // Y 方向补偿
            out vec2 fTexCoord;

            void main() {
                // 1. 应用补偿缩放（使图层在投影后充满屏幕）
                vec4 scaledPos = vec4(
                    vPosition.x * uCompensationX,
                    vPosition.y * uCompensationY,
                    vPosition.z,
                    vPosition.w
                );

                // 2. 应用模型变换（旋转 + 平移）
                vec4 worldPos = uModelMatrix * scaledPos;

                // 3. 直接应用投影变换（不做动态补偿，由投影矩阵类型决定效果）
                gl_Position = uProjectionMatrix * worldPos;
                fTexCoord = vTexCoord;
            }
        """.trimIndent()

        // 片段着色器代码（支持预乘Alpha + Alpha测试）
        // 注意：所有边框（内部和外部）都在 BrightnessPass 中渲染
        private val FRAGMENT_SHADER_CODE = """
            #version 320 es
            precision mediump float;

            in vec2 fTexCoord;
            uniform sampler2D uTexture;
            uniform bool uHighlightFrame;       // 是否启用高亮边框
            uniform float uFrameWidth;          // 边框宽度（纹理坐标空间）
            uniform bool uFrameOutside;         // 边框是否在外部
            out vec4 fragColor;

            void main() {
                // 内部边框模式：需要重新映射纹理坐标（将bitmap缩小到中间区域）
                // 边框区域由 BrightnessPass 渲染，这里只渲染内容
                if (uHighlightFrame && !uFrameOutside) {
                    // 检查是否在边框区域（边框区域在 ColorPass 中不渲染内容）
                    bool isFrame = fTexCoord.x < uFrameWidth ||
                                   fTexCoord.x > 1.0 - uFrameWidth ||
                                   fTexCoord.y < uFrameWidth ||
                                   fTexCoord.y > 1.0 - uFrameWidth;

                    if (isFrame) {
                        // 边框区域：边框发光由 BrightnessPass 渲染。
                        // 这里不 discard，输出全透明以便仍然写入深度缓冲：
                        // - 解决边框区域深度缺失导致的辉光穿插/遮挡异常（BrightnessPass 读取 ColorPass 深度）。
                        // - 注意：输出透明不会覆盖已绘制的背景颜色（如需“相框盖住背后”，应在 ColorPass 输出不透明底色）。
                        fragColor = vec4(0.0, 0.0, 0.0, 0.0);
                        return;
                    }

                    // 内容区域：重新映射纹理坐标
                    vec2 innerCoord = (fTexCoord - uFrameWidth) / (1.0 - 2.0 * uFrameWidth);
                    vec4 texColor = texture(uTexture, innerCoord);

                    if (texColor.a < 0.01) {
                        discard;
                    }

                    vec3 premultipliedColor = texColor.rgb * texColor.a;
                    fragColor = vec4(premultipliedColor, texColor.a);
                } else {
                    // 未启用边框 或 外部边框模式
                    // 外部边框在 BrightnessPass 中渲染，这里只渲染内容
                    vec4 texColor = texture(uTexture, fTexCoord);

                    // Alpha测试：丢弃透明像素，防止透明区域写入深度缓冲
                    if (texColor.a < 0.01) {
                        discard;
                    }

                    // 预乘Alpha：将颜色与alpha相乘，避免混合时产生黑点
                    vec3 premultipliedColor = texColor.rgb * texColor.a;
                    fragColor = vec4(premultipliedColor, texColor.a);
                }
            }
        """.trimIndent()

        // 简单模式:Alpha边界检测片段着色器
        private val SIMPLE_EDGE_FRAGMENT_SHADER = """
            #version 320 es
            precision mediump float;

            in vec2 fTexCoord;
            uniform sampler2D uTexture;
            uniform float uEdgeThreshold;      // 边缘检测阈值
            uniform float uEdgeGlowIntensity;  // 边缘辉光强度
            uniform bool uHighlightFrame;      // 是否启用边框
            uniform float uFrameWidth;         // 边框宽度（纹理坐标空间）
            uniform bool uFrameOutside;        // 边框是否在外部
            out vec4 fragColor;

            void main() {
                // 内部边框模式：先过滤边框区域，再重映射内容区域的纹理坐标
                // 与 ColorPass 保持完全一致的处理逻辑
                vec2 samplingCoord = fTexCoord;
                if (uHighlightFrame && !uFrameOutside) {
                    // 检查是否在边框区域
                    bool isFrame = fTexCoord.x < uFrameWidth ||
                                   fTexCoord.x > 1.0 - uFrameWidth ||
                                   fTexCoord.y < uFrameWidth ||
                                   fTexCoord.y > 1.0 - uFrameWidth;
                    if (isFrame) {
                        discard;  // 边框区域由边框着色器渲染，边缘检测不处理
                    }
                    // 内容区域：重映射纹理坐标（此时 fTexCoord ∈ [frameWidth, 1-frameWidth]）
                    // 重映射后 samplingCoord 保证在 [0, 1] 范围内
                    samplingCoord = (fTexCoord - uFrameWidth) / (1.0 - 2.0 * uFrameWidth);
                }

                // 获取纹理尺寸
                vec2 texelSize = 1.0 / vec2(textureSize(uTexture, 0));

                // 内部边框模式：补偿纹理坐标缩放，确保采样间隔正确
                // 重映射将 [frameWidth, 1-frameWidth] 映射到 [0, 1]，缩放因子 = 1 - 2*frameWidth
                // texelSize 需要除以缩放因子来补偿，否则采样间隔过大会跳过 Alpha 边界
                if (uHighlightFrame && !uFrameOutside) {
                    float scaleFactor = 1.0 - 2.0 * uFrameWidth;
                    texelSize = texelSize / scaleFactor;
                }

                // 采样中心像素和4个邻域像素的Alpha值（使用重映射后的坐标）
                float center = texture(uTexture, samplingCoord).a;
                float left   = texture(uTexture, samplingCoord + vec2(-texelSize.x, 0.0)).a;
                float right  = texture(uTexture, samplingCoord + vec2( texelSize.x, 0.0)).a;
                float top    = texture(uTexture, samplingCoord + vec2(0.0,  texelSize.y)).a;
                float bottom = texture(uTexture, samplingCoord + vec2(0.0, -texelSize.y)).a;

                // 计算Alpha梯度(检测透明边界)
                float gradientX = abs(right - left);
                float gradientY = abs(top - bottom);
                float edgeStrength = sqrt(gradientX * gradientX + gradientY * gradientY);

                // 边缘阈值过滤
                if (edgeStrength < uEdgeThreshold) {
                    discard;  // 丢弃弱边缘
                }

                // 输出边缘强度(白色辉光)
                float glowValue = edgeStrength * uEdgeGlowIntensity;
                fragColor = vec4(glowValue, glowValue, glowValue, 1.0);
            }
        """.trimIndent()

        // 详细模式:Sobel边缘检测片段着色器
        private val DETAILED_EDGE_FRAGMENT_SHADER = """
            #version 320 es
            precision mediump float;

            in vec2 fTexCoord;
            uniform sampler2D uTexture;
            uniform float uEdgeThreshold;      // 边缘检测阈值
            uniform float uEdgeGlowIntensity;  // 边缘辉光强度
            uniform bool uHighlightFrame;      // 是否启用边框
            uniform float uFrameWidth;         // 边框宽度（纹理坐标空间）
            uniform bool uFrameOutside;        // 边框是否在外部
            out vec4 fragColor;

            void main() {
                // 内部边框模式：先过滤边框区域，再重映射内容区域的纹理坐标
                // 与 ColorPass 保持完全一致的处理逻辑
                vec2 samplingCoord = fTexCoord;
                if (uHighlightFrame && !uFrameOutside) {
                    // 检查是否在边框区域
                    bool isFrame = fTexCoord.x < uFrameWidth ||
                                   fTexCoord.x > 1.0 - uFrameWidth ||
                                   fTexCoord.y < uFrameWidth ||
                                   fTexCoord.y > 1.0 - uFrameWidth;
                    if (isFrame) {
                        discard;  // 边框区域由边框着色器渲染，边缘检测不处理
                    }
                    // 内容区域：重映射纹理坐标（此时 fTexCoord ∈ [frameWidth, 1-frameWidth]）
                    // 重映射后 samplingCoord 保证在 [0, 1] 范围内
                    samplingCoord = (fTexCoord - uFrameWidth) / (1.0 - 2.0 * uFrameWidth);
                }

                // 获取纹理尺寸
                vec2 texelSize = 1.0 / vec2(textureSize(uTexture, 0));

                // 内部边框模式：补偿纹理坐标缩放，确保采样间隔正确
                // 重映射将 [frameWidth, 1-frameWidth] 映射到 [0, 1]，缩放因子 = 1 - 2*frameWidth
                // texelSize 需要除以缩放因子来补偿，否则 Sobel 采样间隔不正确
                if (uHighlightFrame && !uFrameOutside) {
                    float scaleFactor = 1.0 - 2.0 * uFrameWidth;
                    texelSize = texelSize / scaleFactor;
                }

                // Sobel算子采样9个邻域像素(使用灰度值，基于重映射后的坐标)
                float tl = texture(uTexture, samplingCoord + vec2(-texelSize.x,  texelSize.y)).r;
                float t  = texture(uTexture, samplingCoord + vec2(0.0,          texelSize.y)).r;
                float tr = texture(uTexture, samplingCoord + vec2( texelSize.x,  texelSize.y)).r;
                float l  = texture(uTexture, samplingCoord + vec2(-texelSize.x, 0.0)).r;
                float r  = texture(uTexture, samplingCoord + vec2( texelSize.x, 0.0)).r;
                float bl = texture(uTexture, samplingCoord + vec2(-texelSize.x, -texelSize.y)).r;
                float b  = texture(uTexture, samplingCoord + vec2(0.0,         -texelSize.y)).r;
                float br = texture(uTexture, samplingCoord + vec2( texelSize.x, -texelSize.y)).r;

                // 计算Sobel梯度
                float gx = -tl - 2.0*l - bl + tr + 2.0*r + br;
                float gy = -tl - 2.0*t - tr + bl + 2.0*b + br;

                // 计算梯度强度
                float edgeStrength = sqrt(gx*gx + gy*gy);

                // 边缘阈值过滤(去除噪声)
                if (edgeStrength < uEdgeThreshold) {
                    discard;  // 丢弃弱边缘
                }

                // 输出边缘强度(白色辉光)
                float glowValue = edgeStrength * uEdgeGlowIntensity;
                fragColor = vec4(glowValue, glowValue, glowValue, 1.0);
            }
        """.trimIndent()

        // 边框发光片段着色器（用于 BrightnessPass 绘制边框，支持内部和外部两种模式）
        private val FRAME_FRAGMENT_SHADER = """
            #version 320 es
            precision mediump float;

            in vec2 fTexCoord;
            uniform float uTexFrameWidth;       // 边框宽度（纹理坐标空间）
            uniform vec3 uFrameColor;           // 边框颜色 RGB
            uniform float uFrameGlowIntensity;  // 边框发光强度
            uniform bool uFrameOutside;         // 边框是否在外部
            out vec4 fragColor;

            void main() {
                if (uFrameOutside) {
                    // 外部边框模式：边框在纹理坐标 [0,1] 之外
                    bool isFrame = fTexCoord.x < 0.0 || fTexCoord.x > 1.0 ||
                                   fTexCoord.y < 0.0 || fTexCoord.y > 1.0;

                    if (!isFrame) {
                        discard;  // 内容区域不渲染，由 ColorPass 处理
                    }

                    // 计算到内容区域边缘的距离
                    float distX = max(max(-fTexCoord.x, fTexCoord.x - 1.0), 0.0);
                    float distY = max(max(-fTexCoord.y, fTexCoord.y - 1.0), 0.0);
                    float dist = sqrt(distX * distX + distY * distY);

                    // 归一化：t=0 在内边缘（最亮），t=1 在外边缘（透明）
                    float t = dist / uTexFrameWidth;

                    // 光衰减
                    float glow = exp(-2.5 * t) * (1.0 - t * t);

                    vec3 glowColor = uFrameColor * glow * uFrameGlowIntensity;
                    fragColor = vec4(glowColor, 1.0);
                } else {
                    // 内部边框模式：边框在纹理坐标 [0,1] 内部边缘
                    bool isFrame = fTexCoord.x < uTexFrameWidth ||
                                   fTexCoord.x > 1.0 - uTexFrameWidth ||
                                   fTexCoord.y < uTexFrameWidth ||
                                   fTexCoord.y > 1.0 - uTexFrameWidth;

                    if (!isFrame) {
                        discard;  // 内容区域不渲染，由 ColorPass 处理
                    }

                    // 计算到内边缘的距离（内边缘在 uTexFrameWidth 处）
                    float distToInnerX = min(fTexCoord.x - uTexFrameWidth, (1.0 - uTexFrameWidth) - fTexCoord.x);
                    float distToInnerY = min(fTexCoord.y - uTexFrameWidth, (1.0 - uTexFrameWidth) - fTexCoord.y);

                    // 将负距离转换为到内边缘的正距离
                    float dxToInner = max(-distToInnerX, 0.0);
                    float dyToInner = max(-distToInnerY, 0.0);

                    // 使用欧几里得距离
                    float distToInner = sqrt(dxToInner * dxToInner + dyToInner * dyToInner);

                    // 归一化：t=0 在内边缘（最亮），t=1 在外边缘
                    float t = distToInner / uTexFrameWidth;
                    t = clamp(t, 0.0, 1.0);

                    // 光衰减
                    float glow = exp(-2.5 * t) * (1.0 - t * t);

                    vec3 glowColor = uFrameColor * glow * uFrameGlowIntensity;
                    fragColor = vec4(glowColor, 1.0);
                }
            }
        """.trimIndent()

        /**
         * 初始化共享资源
         * 只在第一个 BitmapLayer 初始化时调用一次
         */
        private fun getOrCreateSharedResources(): SharedResources {
            val currentHandle = GlContextUtils.currentEglContextHandle()

            val cached = sharedResources.get()
            if (cached != null && cached.eglContextHandle == currentHandle) {
                return cached
            }

            // 如果同一线程的 EGLContext 发生变化（理论上很少见）：
            // - 不要在新 EGLContext 中尝试删除旧 EGLContext 的 program（可能触发 GL 错误）。
            // - 直接丢弃旧引用，在新上下文中重建即可。

            val colorProgram = RenderUtils.createProgram(VERTEX_SHADER_CODE, FRAGMENT_SHADER_CODE)
            val colorResources = ColorProgramResources(
                program = colorProgram,
                modelMatrixHandle = GLES32.glGetUniformLocation(colorProgram, "uModelMatrix"),
                projectionMatrixHandle = GLES32.glGetUniformLocation(colorProgram, "uProjectionMatrix"),
                textureHandle = GLES32.glGetUniformLocation(colorProgram, "uTexture"),
                compensationXHandle = GLES32.glGetUniformLocation(colorProgram, "uCompensationX"),
                compensationYHandle = GLES32.glGetUniformLocation(colorProgram, "uCompensationY"),
                highlightFrameHandle = GLES32.glGetUniformLocation(colorProgram, "uHighlightFrame"),
                frameWidthHandle = GLES32.glGetUniformLocation(colorProgram, "uFrameWidth"),
                frameOutsideHandle = GLES32.glGetUniformLocation(colorProgram, "uFrameOutside")
            )

            val simpleEdgeProgram = RenderUtils.createProgram(VERTEX_SHADER_CODE, SIMPLE_EDGE_FRAGMENT_SHADER)
            val simpleEdgeResources = EdgeProgramResources(
                program = simpleEdgeProgram,
                modelMatrixHandle = GLES32.glGetUniformLocation(simpleEdgeProgram, "uModelMatrix"),
                projectionMatrixHandle = GLES32.glGetUniformLocation(simpleEdgeProgram, "uProjectionMatrix"),
                textureHandle = GLES32.glGetUniformLocation(simpleEdgeProgram, "uTexture"),
                thresholdHandle = GLES32.glGetUniformLocation(simpleEdgeProgram, "uEdgeThreshold"),
                glowIntensityHandle = GLES32.glGetUniformLocation(simpleEdgeProgram, "uEdgeGlowIntensity"),
                compensationXHandle = GLES32.glGetUniformLocation(simpleEdgeProgram, "uCompensationX"),
                compensationYHandle = GLES32.glGetUniformLocation(simpleEdgeProgram, "uCompensationY"),
                highlightFrameHandle = GLES32.glGetUniformLocation(simpleEdgeProgram, "uHighlightFrame"),
                frameWidthHandle = GLES32.glGetUniformLocation(simpleEdgeProgram, "uFrameWidth"),
                frameOutsideHandle = GLES32.glGetUniformLocation(simpleEdgeProgram, "uFrameOutside")
            )

            val detailedEdgeProgram = RenderUtils.createProgram(VERTEX_SHADER_CODE, DETAILED_EDGE_FRAGMENT_SHADER)
            val detailedEdgeResources = EdgeProgramResources(
                program = detailedEdgeProgram,
                modelMatrixHandle = GLES32.glGetUniformLocation(detailedEdgeProgram, "uModelMatrix"),
                projectionMatrixHandle = GLES32.glGetUniformLocation(detailedEdgeProgram, "uProjectionMatrix"),
                textureHandle = GLES32.glGetUniformLocation(detailedEdgeProgram, "uTexture"),
                thresholdHandle = GLES32.glGetUniformLocation(detailedEdgeProgram, "uEdgeThreshold"),
                glowIntensityHandle = GLES32.glGetUniformLocation(detailedEdgeProgram, "uEdgeGlowIntensity"),
                compensationXHandle = GLES32.glGetUniformLocation(detailedEdgeProgram, "uCompensationX"),
                compensationYHandle = GLES32.glGetUniformLocation(detailedEdgeProgram, "uCompensationY"),
                highlightFrameHandle = GLES32.glGetUniformLocation(detailedEdgeProgram, "uHighlightFrame"),
                frameWidthHandle = GLES32.glGetUniformLocation(detailedEdgeProgram, "uFrameWidth"),
                frameOutsideHandle = GLES32.glGetUniformLocation(detailedEdgeProgram, "uFrameOutside")
            )

            // 编译边框发光着色器（用于 BrightnessPass 绘制内部和外部边框）
            val frameProgram = RenderUtils.createProgram(VERTEX_SHADER_CODE, FRAME_FRAGMENT_SHADER)
            val frameResources = FrameProgramResources(
                program = frameProgram,
                modelMatrixHandle = GLES32.glGetUniformLocation(frameProgram, "uModelMatrix"),
                projectionMatrixHandle = GLES32.glGetUniformLocation(frameProgram, "uProjectionMatrix"),
                compensationXHandle = GLES32.glGetUniformLocation(frameProgram, "uCompensationX"),
                compensationYHandle = GLES32.glGetUniformLocation(frameProgram, "uCompensationY"),
                texFrameWidthHandle = GLES32.glGetUniformLocation(frameProgram, "uTexFrameWidth"),
                frameColorHandle = GLES32.glGetUniformLocation(frameProgram, "uFrameColor"),
                frameGlowIntensityHandle = GLES32.glGetUniformLocation(frameProgram, "uFrameGlowIntensity"),
                frameOutsideHandle = GLES32.glGetUniformLocation(frameProgram, "uFrameOutside")
            )

            val created = SharedResources(
                eglContextHandle = currentHandle,
                color = colorResources,
                simpleEdge = simpleEdgeResources,
                detailedEdge = detailedEdgeResources,
                frame = frameResources
            )
            sharedResources.set(created)

            val initIndex = sharedInitCount.incrementAndGet()
            Log.i("BitmapLayer", "已初始化 BitmapLayer 共享 shader 资源（每线程）：count=$initIndex")

            return created
        }

        /**
         * 释放共享资源
         * 在所有 BitmapLayer 都不再使用时调用
         */
        fun releaseSharedResources() {
            // 说明：
            // - 共享资源现在是 ThreadLocal（按 GL 线程/EGLContext 隔离），不再有“全局唯一一份”可统一释放。
            // - 这里保留方法以兼容旧调用点（当前工程中也未实际调用），仅释放当前线程的那一份。
            val currentHandle = GlContextUtils.currentEglContextHandle()

            val cached = sharedResources.get()
            if (cached != null && cached.eglContextHandle == currentHandle) {
                cached.release()
            }
            sharedResources.remove()
        }
    }

    // ==================== 实例资源 ====================
    // 位图（延迟加载时为 null，在 initialize() 中加载）
    private var bitmap: Bitmap? = null

    // 纹理ID
    private var textureId: Int = 0

    // 内容区域 VBO 和 VAO（纹理坐标在 [0,1] 范围内）
    private var contentVbo: Int = 0
    private var contentVao: Int = 0

    // 边框区域 VBO 和 VAO（仅当 frameOutside=true 时使用，纹理坐标超出 [0,1]）
    private var frameVbo: Int = 0
    private var frameVao: Int = 0

    // 顶点缓冲区
    private var contentVertexBuffer: FloatBuffer? = null
    private var frameVertexBuffer: FloatBuffer? = null

    // 纹理坐标空间的边框宽度（用于 BrightnessPass 边框渲染）
    private var texFrameWidth: Float = 0f

    // 模型矩阵
    private val modelMatrix = FloatArray(16)

    // ==================== 渲染接口实现 ====================

    /**
     * 是否需要亮度Pass（边缘辉光或边框都需要在 BrightnessPass 中渲染）
     */
    override val needsBrightnessPass: Boolean
        get() = enableEdgeGlow || highlightFrame  // 所有边框（内部和外部）都在 BrightnessPass 中渲染

    override fun initialize() {
        // 初始化共享资源（同一 GL 线程共享，避免跨 EGLContext 复用导致 uniform/矩阵不生效）
        getOrCreateSharedResources()

        // 加载 Bitmap（根据来源类型）
        bitmap = when (val source = bitmapSource) {
            is BitmapSource.FromBitmap -> source.bitmap
            is BitmapSource.FromAsset -> loadBitmapFromAsset(source.context, source.assetPath)
        }

        // 检查 Bitmap 是否加载成功
        if (bitmap == null) {
            Log.e("BitmapLayer", "Bitmap 加载失败，跳过纹理初始化")
            return
        }

        Log.i("BitmapLayer", "Bitmap 加载成功: ${bitmap!!.width}x${bitmap!!.height}")

        // ==================== 创建内容区域顶点数据 ====================
        // 内容区域：纹理坐标严格在 [0,1] 范围内，用于 ColorPass 和边缘检测
        val contentVertices = floatArrayOf(
            // 位置(x, y)       纹理坐标(u, v)
            left, top,         0f, 0f,    // 左上
            left, bottom,      0f, 1f,    // 左下
            right, bottom,     1f, 1f,    // 右下
            left, top,         0f, 0f,    // 左上
            right, bottom,     1f, 1f,    // 右下
            right, top,        1f, 0f     // 右上
        )

        // 创建内容区域顶点缓冲区
        val contentBb = ByteBuffer.allocateDirect(contentVertices.size * 4)
        contentBb.order(ByteOrder.nativeOrder())
        contentVertexBuffer = contentBb.asFloatBuffer()
        contentVertexBuffer?.put(contentVertices)
        contentVertexBuffer?.position(0)

        // 创建内容区域 VBO
        val contentVbos = IntArray(1)
        GLES32.glGenBuffers(1, contentVbos, 0)
        contentVbo = contentVbos[0]

        // 绑定并上传内容区域顶点数据到 VBO
        GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, contentVbo)
        GLES32.glBufferData(
            GLES32.GL_ARRAY_BUFFER,
            contentVertices.size * 4,
            contentVertexBuffer,
            GLES32.GL_STATIC_DRAW
        )

        // 创建内容区域 VAO
        val contentVaos = IntArray(1)
        GLES32.glGenVertexArrays(1, contentVaos, 0)
        contentVao = contentVaos[0]

        // 绑定内容区域 VAO 并配置顶点属性
        GLES32.glBindVertexArray(contentVao)
        GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, contentVbo)

        // 位置属性（每个顶点前2个float）
        GLES32.glEnableVertexAttribArray(POSITION_ATTR_LOCATION)
        GLES32.glVertexAttribPointer(
            POSITION_ATTR_LOCATION,
            2,                      // 每个位置2个分量(x, y)
            GLES32.GL_FLOAT,        // 数据类型
            false,                  // 不需要归一化
            4 * 4,                  // 步长（4个float，每个4字节）
            0                       // VBO 偏移量（从开头开始）
        )

        // 纹理坐标属性（每个顶点后2个float）
        GLES32.glEnableVertexAttribArray(TEXCOORD_ATTR_LOCATION)
        GLES32.glVertexAttribPointer(
            TEXCOORD_ATTR_LOCATION,
            2,                      // 每个纹理坐标2个分量(u, v)
            GLES32.GL_FLOAT,        // 数据类型
            false,                  // 不需要归一化
            4 * 4,                  // 步长（4个float，每个4字节）
            2 * 4                   // VBO 偏移量（跳过前2个float）
        )

        // 解绑内容区域 VAO
        GLES32.glBindVertexArray(0)
        GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, 0)

        // ==================== 创建边框区域顶点数据（仅当 frameOutside=true 时）====================
        if (highlightFrame && frameOutside) {
            val expand = frameWidth
            // 计算纹理坐标的扩展量（按顶点坐标宽高比例）
            val texExpandX = expand / (right - left)
            val texExpandY = expand / (top - bottom)

            // 保存纹理坐标空间的边框宽度，用于 BrightnessPass
            texFrameWidth = texExpandX

            // 边框区域顶点：扩展的顶点坐标，纹理坐标超出 [0,1]
            val frameVertices = floatArrayOf(
                // 位置(x, y)                      纹理坐标(u, v)
                left - expand, top + expand,      -texExpandX, -texExpandY,           // 左上
                left - expand, bottom - expand,   -texExpandX, 1f + texExpandY,       // 左下
                right + expand, bottom - expand,  1f + texExpandX, 1f + texExpandY,   // 右下
                left - expand, top + expand,      -texExpandX, -texExpandY,           // 左上
                right + expand, bottom - expand,  1f + texExpandX, 1f + texExpandY,   // 右下
                right + expand, top + expand,     1f + texExpandX, -texExpandY        // 右上
            )

            // 创建边框区域顶点缓冲区
            val frameBb = ByteBuffer.allocateDirect(frameVertices.size * 4)
            frameBb.order(ByteOrder.nativeOrder())
            frameVertexBuffer = frameBb.asFloatBuffer()
            frameVertexBuffer?.put(frameVertices)
            frameVertexBuffer?.position(0)

            // 创建边框区域 VBO
            val frameVbos = IntArray(1)
            GLES32.glGenBuffers(1, frameVbos, 0)
            frameVbo = frameVbos[0]

            // 绑定并上传边框区域顶点数据到 VBO
            GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, frameVbo)
            GLES32.glBufferData(
                GLES32.GL_ARRAY_BUFFER,
                frameVertices.size * 4,
                frameVertexBuffer,
                GLES32.GL_STATIC_DRAW
            )

            // 创建边框区域 VAO
            val frameVaos = IntArray(1)
            GLES32.glGenVertexArrays(1, frameVaos, 0)
            frameVao = frameVaos[0]

            // 绑定边框区域 VAO 并配置顶点属性
            GLES32.glBindVertexArray(frameVao)
            GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, frameVbo)

            // 位置属性
            GLES32.glEnableVertexAttribArray(POSITION_ATTR_LOCATION)
            GLES32.glVertexAttribPointer(
                POSITION_ATTR_LOCATION,
                2, GLES32.GL_FLOAT, false, 4 * 4, 0
            )

            // 纹理坐标属性
            GLES32.glEnableVertexAttribArray(TEXCOORD_ATTR_LOCATION)
            GLES32.glVertexAttribPointer(
                TEXCOORD_ATTR_LOCATION,
                2, GLES32.GL_FLOAT, false, 4 * 4, 2 * 4
            )

            // 解绑边框区域 VAO
            GLES32.glBindVertexArray(0)
            GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, 0)

            Log.i("BitmapLayer", "边框区域 VAO 创建成功，texFrameWidth=$texFrameWidth")
        }

        // 创建并加载纹理
        val textures = IntArray(1)
        GLES32.glGenTextures(1, textures, 0)
        textureId = textures[0]

        // 绑定纹理
        GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, textureId)

        // 设置纹理参数
        GLES32.glTexParameteri(GLES32.GL_TEXTURE_2D, GLES32.GL_TEXTURE_MIN_FILTER, GLES32.GL_LINEAR)
        GLES32.glTexParameteri(GLES32.GL_TEXTURE_2D, GLES32.GL_TEXTURE_MAG_FILTER, GLES32.GL_LINEAR)
        GLES32.glTexParameteri(GLES32.GL_TEXTURE_2D, GLES32.GL_TEXTURE_WRAP_S, GLES32.GL_CLAMP_TO_EDGE)
        GLES32.glTexParameteri(GLES32.GL_TEXTURE_2D, GLES32.GL_TEXTURE_WRAP_T, GLES32.GL_CLAMP_TO_EDGE)

        // 上传位图数据到纹理
        bitmap?.let {
            GLUtils.texImage2D(GLES32.GL_TEXTURE_2D, 0, it, 0)
            Log.i("BitmapLayer", "纹理上传成功，ID: $textureId")
        } ?: run {
            Log.e("BitmapLayer", "bitmap 为 null，无法上传纹理")
        }

        // 生成 mipmap（可选，提升渲染质量）
        GLES32.glGenerateMipmap(GLES32.GL_TEXTURE_2D)

        // 解绑纹理
        GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, 0)
    }

    override fun drawColorPass(
        projectionMatrix: FloatArray,
        offsetX: Float,
        offsetY: Float,
        rotationAngle: Float,
        rotationAxis: FloatArray
    ) {
        // 如果未成功初始化，跳过渲染（防止 OpenGL 状态污染）
        if (textureId == 0 || contentVao == 0) {
            Log.w("BitmapLayer", "跳过 colorPass 渲染：textureId=$textureId, contentVao=$contentVao")
            return
        }

        // 计算此图层的视差偏移
        val layerOffsetX = offsetX * parallaxFactor
        val layerOffsetY = offsetY * parallaxFactor

        val shared = getOrCreateSharedResources()
        val handles = shared.color

        // 使用共享的着色器程序（同线程共享）
        GLES32.glUseProgram(handles.program)

        // 绑定内容区域 VAO（纹理坐标在 [0,1] 范围内）
        GLES32.glBindVertexArray(contentVao)

        // 计算旋转角度（如果支持旋转）
        val actualAngle = if (rotationFactor > 0.001f) rotationAngle * rotationFactor else 0f

        // 正交投影：补偿因子直接为 aspectRatio 和 1.0
        val compensationX = aspectRatio
        val compensationY = 1.0f

        // 创建模型矩阵
        android.opengl.Matrix.setIdentityM(modelMatrix, 0)

        // 正交投影：使用 baseZ 保持图层深度顺序（不影响大小，只影响深度测试）
        android.opengl.Matrix.translateM(modelMatrix, 0, layerOffsetX, layerOffsetY, baseZ)

        // 应用旋转(如果旋转系数 > 0)
        if (rotationFactor > 0.001f && Math.abs(actualAngle) > 0.001f) {
            android.opengl.Matrix.rotateM(
                modelMatrix, 0,
                actualAngle,
                rotationAxis[0], rotationAxis[1], rotationAxis[2]
            )
        }

        // ========== 调试日志开始 ==========
//        Log.d("BitmapLayer", "=== drawColorPass 开始 ===")
//        Log.d("BitmapLayer", "输入参数: offsetX=$offsetX, offsetY=$offsetY, rotationAngle=$rotationAngle")
//        Log.d("BitmapLayer", "旋转轴: [${rotationAxis[0]}, ${rotationAxis[1]}, ${rotationAxis[2]}]")
//        Log.d("BitmapLayer", "OpenGL资源: program=${handles.program}, contentVao=$contentVao, textureId=$textureId")
//        Log.d(
//            "BitmapLayer",
//            "Handles: modelMatrix=${handles.modelMatrixHandle}, projMatrix=${handles.projectionMatrixHandle}"
//        )
//        Log.d(
//            "BitmapLayer",
//            "Handles: compensationX=${handles.compensationXHandle}, compensationY=${handles.compensationYHandle}"
//        )
//        Log.d(
//            "BitmapLayer",
//            "Handles: highlightFrame=${handles.highlightFrameHandle}, frameWidth=${handles.frameWidthHandle}"
//        )
//        Log.d(
//            "BitmapLayer",
//            "Handles: frameOutside=${handles.frameOutsideHandle}"
//        )
//        Log.d("BitmapLayer", "Handles: texture=${handles.textureHandle}")
//        Log.d("BitmapLayer", "AttribLocations: position=$POSITION_ATTR_LOCATION, texCoord=$TEXCOORD_ATTR_LOCATION")
//        Log.d("BitmapLayer", "图层参数: aspectRatio=$aspectRatio, baseZ=$baseZ")
//        Log.d("BitmapLayer", "图层参数: parallaxFactor=$parallaxFactor, rotationFactor=$rotationFactor")
//        Log.d("BitmapLayer", "图层边界: left=$left, right=$right, bottom=$bottom, top=$top")
//        Log.d("BitmapLayer", "边框设置: highlightFrame=$highlightFrame, frameWidth=$frameWidth, frameOutside=$frameOutside")
//        Log.d("BitmapLayer", "边框颜色: [${frameColor[0]}, ${frameColor[1]}, ${frameColor[2]}], glowIntensity=$frameGlowIntensity")
//        Log.d("BitmapLayer", "计算值: layerOffsetX=$layerOffsetX, layerOffsetY=$layerOffsetY")
//        Log.d("BitmapLayer", "计算值: actualAngle=$actualAngle, compensationX=$compensationX, compensationY=$compensationY")
//        Log.d("BitmapLayer", "投影矩阵: [${projectionMatrix[0]}, ${projectionMatrix[1]}, ${projectionMatrix[2]}, ${projectionMatrix[3]}, ...]")
//        Log.d("BitmapLayer", "投影矩阵: [..., ${projectionMatrix[12]}, ${projectionMatrix[13]}, ${projectionMatrix[14]}, ${projectionMatrix[15]}]")
//        Log.d("BitmapLayer", "模型矩阵: [${modelMatrix[0]}, ${modelMatrix[1]}, ${modelMatrix[2]}, ${modelMatrix[3]}, ...]")
//        Log.d("BitmapLayer", "模型矩阵: [..., ${modelMatrix[12]}, ${modelMatrix[13]}, ${modelMatrix[14]}, ${modelMatrix[15]}]")
        // ========== 调试日志结束 ==========

        // 传递模型矩阵
        GLES32.glUniformMatrix4fv(handles.modelMatrixHandle, 1, false, modelMatrix, 0)

        // 传递投影矩阵（统一使用正交投影）
        GLES32.glUniformMatrix4fv(handles.projectionMatrixHandle, 1, false, projectionMatrix, 0)

        // 传递补偿 uniform 值
        GLES32.glUniform1f(handles.compensationXHandle, compensationX)
        GLES32.glUniform1f(handles.compensationYHandle, compensationY)

        // 传递高亮边框 uniform 值（仅用于内容区域的纹理坐标重映射）
        // 注意：边框发光已移至 BrightnessPass，这里只传递边框相关的布局参数
        GLES32.glUniform1i(handles.highlightFrameHandle, if (highlightFrame) 1 else 0)
        GLES32.glUniform1f(handles.frameWidthHandle, frameWidth)
        GLES32.glUniform1i(handles.frameOutsideHandle, if (frameOutside) 1 else 0)

        // 激活并绑定纹理
        GLES32.glActiveTexture(GLES32.GL_TEXTURE0)
        GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, textureId)
        GLES32.glUniform1i(handles.textureHandle, 0)

        // 绘制四边形（两个三角形）
        GLES32.glDrawArrays(GLES32.GL_TRIANGLES, 0, 6)

        // 解绑资源
        GLES32.glBindVertexArray(0)
        GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, 0)
    }

    /**
     * 绘制亮度Pass（边缘检测 + 边框发光）
     */
    override fun drawBrightnessPass(
        projectionMatrix: FloatArray,
        offsetX: Float,
        offsetY: Float,
        rotationAngle: Float,
        rotationAxis: FloatArray
    ) {
        // 如果既不需要边缘辉光也不需要边框，直接返回
        if (!enableEdgeGlow && !highlightFrame) return

        // 如果未成功初始化，跳过渲染（防止 OpenGL 状态污染）
        if (textureId == 0 || contentVao == 0) {
            Log.w("BitmapLayer", "跳过 brightnessPass 渲染：textureId=$textureId, contentVao=$contentVao")
            return
        }

        // 计算此图层的视差偏移(与drawColorPass相同)
        val layerOffsetX = offsetX * parallaxFactor
        val layerOffsetY = offsetY * parallaxFactor

        val shared = getOrCreateSharedResources()

        // 计算旋转角度（与 drawColorPass 保持一致）
        val actualAngle = if (rotationFactor > 0.001f) rotationAngle * rotationFactor else 0f

        // 正交投影：补偿因子直接为 aspectRatio 和 1.0
        val compensationX = aspectRatio
        val compensationY = 1.0f

        // 创建模型矩阵
        android.opengl.Matrix.setIdentityM(modelMatrix, 0)

        // 正交投影：使用 baseZ 保持图层深度顺序（不影响大小，只影响深度测试）
        android.opengl.Matrix.translateM(modelMatrix, 0, layerOffsetX, layerOffsetY, baseZ)

        // 应用旋转(如果旋转系数 > 0)
        if (rotationFactor > 0.001f && Math.abs(actualAngle) > 0.001f) {
            android.opengl.Matrix.rotateM(
                modelMatrix, 0,
                actualAngle,
                rotationAxis[0], rotationAxis[1], rotationAxis[2]
            )
        }

        // ==================== 第一步：绘制边缘检测（如果启用）====================
        if (enableEdgeGlow) {
            val edge = when (edgeMode) {
                EdgeMode.SIMPLE -> shared.simpleEdge
                EdgeMode.DETAILED -> shared.detailedEdge
            }

            // 使用选定的边缘检测着色器程序
            GLES32.glUseProgram(edge.program)

            // 绑定内容区域 VAO（纹理坐标在 [0,1] 范围内）
            GLES32.glBindVertexArray(contentVao)

            // 传递模型矩阵
            GLES32.glUniformMatrix4fv(edge.modelMatrixHandle, 1, false, modelMatrix, 0)

            // 传递投影矩阵（统一使用正交投影）
            GLES32.glUniformMatrix4fv(edge.projectionMatrixHandle, 1, false, projectionMatrix, 0)

            // 传递补偿 uniform 值
            GLES32.glUniform1f(edge.compensationXHandle, compensationX)
            GLES32.glUniform1f(edge.compensationYHandle, compensationY)

            // 激活并绑定纹理
            GLES32.glActiveTexture(GLES32.GL_TEXTURE0)
            GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, textureId)
            GLES32.glUniform1i(edge.textureHandle, 0)

            // 传递边缘检测参数
            GLES32.glUniform1f(edge.thresholdHandle, edgeThreshold)
            GLES32.glUniform1f(edge.glowIntensityHandle, edgeGlowIntensity)

            // 传递边框参数（用于内部边框模式下过滤边框区域）
            GLES32.glUniform1i(edge.highlightFrameHandle, if (highlightFrame) 1 else 0)
            GLES32.glUniform1f(edge.frameWidthHandle, frameWidth)
            GLES32.glUniform1i(edge.frameOutsideHandle, if (frameOutside) 1 else 0)

            // 绘制四边形(两个三角形)
            GLES32.glDrawArrays(GLES32.GL_TRIANGLES, 0, 6)

            // 解绑资源
            GLES32.glBindVertexArray(0)
            GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, 0)
        }

        // ==================== 第二步：绘制边框发光（内部或外部）====================
        if (highlightFrame) {
            val frame = shared.frame

            // 使用边框发光着色器程序
            GLES32.glUseProgram(frame.program)

            // 根据 frameOutside 选择 VAO
            if (frameOutside && frameVao != 0) {
                // 外部边框模式：使用扩展的边框 VAO（纹理坐标超出 [0,1]）
                GLES32.glBindVertexArray(frameVao)
            } else {
                // 内部边框模式：使用内容 VAO（纹理坐标在 [0,1] 范围内）
                GLES32.glBindVertexArray(contentVao)
            }

            // 传递模型矩阵
            GLES32.glUniformMatrix4fv(frame.modelMatrixHandle, 1, false, modelMatrix, 0)

            // 传递投影矩阵
            GLES32.glUniformMatrix4fv(frame.projectionMatrixHandle, 1, false, projectionMatrix, 0)

            // 传递补偿 uniform 值
            GLES32.glUniform1f(frame.compensationXHandle, compensationX)
            GLES32.glUniform1f(frame.compensationYHandle, compensationY)

            // 传递边框参数
            // 内部边框使用 frameWidth（顶点空间），外部边框使用 texFrameWidth（纹理坐标空间）
            val actualFrameWidth = if (frameOutside) texFrameWidth else frameWidth
            GLES32.glUniform1f(frame.texFrameWidthHandle, actualFrameWidth)
            GLES32.glUniform3fv(frame.frameColorHandle, 1, frameColor, 0)
            GLES32.glUniform1f(frame.frameGlowIntensityHandle, frameGlowIntensity)
            GLES32.glUniform1i(frame.frameOutsideHandle, if (frameOutside) 1 else 0)

            // 绘制四边形(两个三角形)
            GLES32.glDrawArrays(GLES32.GL_TRIANGLES, 0, 6)

            // 解绑资源
            GLES32.glBindVertexArray(0)
        }
    }

    override fun release() {
        // 释放纹理
        if (textureId != 0) {
            GLES32.glDeleteTextures(1, intArrayOf(textureId), 0)
            textureId = 0
        }

        // 释放内容区域 VBO
        if (contentVbo != 0) {
            GLES32.glDeleteBuffers(1, intArrayOf(contentVbo), 0)
            contentVbo = 0
        }

        // 释放内容区域 VAO
        if (contentVao != 0) {
            GLES32.glDeleteVertexArrays(1, intArrayOf(contentVao), 0)
            contentVao = 0
        }

        // 释放边框区域 VBO
        if (frameVbo != 0) {
            GLES32.glDeleteBuffers(1, intArrayOf(frameVbo), 0)
            frameVbo = 0
        }

        // 释放边框区域 VAO
        if (frameVao != 0) {
            GLES32.glDeleteVertexArrays(1, intArrayOf(frameVao), 0)
            frameVao = 0
        }

        contentVertexBuffer = null
        frameVertexBuffer = null
    }

    // ==================== 辅助方法 ====================

    /**
     * 从 Assets 加载 Bitmap
     * @param context 应用上下文
     * @param assetPath Assets 中的文件路径
     * @return 加载成功返回 Bitmap，失败返回 null
     */
    private fun loadBitmapFromAsset(context: Context, assetPath: String): Bitmap? {
        return try {
            // 使用 applicationContext 确保 Context 有效
            context.applicationContext.assets.open(assetPath).use { stream ->
                BitmapFactory.decodeStream(stream).also { bmp ->
                    if (bmp != null) {
                        Log.i("BitmapLayer", "成功从 Assets 加载: $assetPath (${bmp.width}x${bmp.height})")
                    } else {
                        Log.e("BitmapLayer", "BitmapFactory.decodeStream 返回 null: $assetPath")
                    }
                }
            }
        } catch (e: Exception) {
            Log.e("BitmapLayer", "加载 Assets 资源失败: $assetPath", e)
            null
        }
    }

    // ==================== equals 和 hashCode ====================

    override fun equals(other: Any?): Boolean {
        if (this === other) return true
        if (javaClass != other?.javaClass) return false
        other as BitmapLayer
        if (bitmapSource != other.bitmapSource) return false
        if (top != other.top) return false
        if (bottom != other.bottom) return false
        if (left != other.left) return false
        if (right != other.right) return false
        if (baseZ != other.baseZ) return false
        if (parallaxFactor != other.parallaxFactor) return false
        return true
    }

    override fun hashCode(): Int {
        var result = bitmapSource.hashCode()
        result = 31 * result + top.hashCode()
        result = 31 * result + bottom.hashCode()
        result = 31 * result + left.hashCode()
        result = 31 * result + right.hashCode()
        result = 31 * result + baseZ.hashCode()
        result = 31 * result + parallaxFactor.hashCode()
        return result
    }

    override fun setAspectRatio(ratio: Float) {
        super.setAspectRatio(ratio)
        // 计算深度补偿
//        depthCompensationX = RenderUtils.calculateDepthCompensationX(baseZ, ratio)
//        depthCompensationY = RenderUtils.calculateDepthCompensationY(baseZ)
    }
}
