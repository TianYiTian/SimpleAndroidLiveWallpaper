package com.tyt.livewallpaperapplication.deprecated.layer

import android.opengl.GLES32
import android.util.Log
import com.tyt.livewallpaperapplication.deprecated.utils.GlContextUtils
import com.tyt.livewallpaperapplication.deprecated.utils.RenderUtils
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * 支持辉光效果的圆形图层（OpenGL ES 3.2 特性）
 * 使用 MRT 同时输出颜色和高亮区域
 *
 * 与 CircleLayer 的区别：
 * - 片段着色器输出到两个颜色附件
 * - 根据亮度自动提取高亮区域
 *
 * @param color RGB颜色数组
 * @param baseZ Z轴深度位置
 * @param radiusScale 相对于内切圆的缩放比例
 * @param parallaxFactor 视差移动系数
 * @param rotationFactor 旋转响应系数（0.0=不旋转, 1.0=标准旋转, 2.0=夸张旋转）
 * @param glowIntensity 发光强度（0.0-2.0）
 */
@Deprecated("测试类")
class BloomCircleLayer(
    val color: FloatArray,
    baseZ: Float,
    val radiusScale: Float,
    parallaxFactor: Float,
    rotationFactor: Float = 0.0f,
    val glowIntensity: Float = 1.0f
) : BaseLayer(baseZ, parallaxFactor, rotationFactor, LayerType.CIRCLE) {

    companion object {
        // 全屏四边形顶点
        private val QUAD_COORDS = floatArrayOf(
            -1.0f,  1.0f,
            -1.0f, -1.0f,
             1.0f, -1.0f,
            -1.0f,  1.0f,
             1.0f, -1.0f,
             1.0f,  1.0f
        )

        private const val POSITION_ATTR_LOCATION = 0

        // 全局亮度阈值（静态存储，所有实例共享）
        private var globalBrightThreshold: Float = 0.6f

        /**
         * 说明：
         * - Wallpaper 预览与设为壁纸时可能同时存在两个 Engine，且各自拥有独立 EGLContext/GLThread。
         * - 如果把 program/uniform/vao/vbo 缓存在全局 companion object，会导致跨 EGLContext 复用到错误对象。
         * - 因此这里使用 ThreadLocal，让每个 GLThread/EGLContext 有独立的一份共享资源。
         */
        private data class ColorPassResources(
            val program: Int,
            val modelMatrixHandle: Int,
            val projectionMatrixHandle: Int,
            val circleColorHandle: Int,
            val circleRadiusHandle: Int,
            val compensationXHandle: Int,
            val compensationYHandle: Int
        )

        private data class BrightnessPassResources(
            val program: Int,
            val modelMatrixHandle: Int,
            val projectionMatrixHandle: Int,
            val circleColorHandle: Int,
            val circleRadiusHandle: Int,
            val glowIntensityHandle: Int,
            val brightThresholdHandle: Int,
            val compensationXHandle: Int,
            val compensationYHandle: Int
        )

        private data class SharedResources(
            val eglContextHandle: Long,
            val vbo: Int,
            val vao: Int,
            val color: ColorPassResources,
            val brightness: BrightnessPassResources
        ) {
            fun release() {
                GLES32.glDeleteProgram(color.program)
                GLES32.glDeleteProgram(brightness.program)
                GLES32.glDeleteBuffers(1, intArrayOf(vbo), 0)
                GLES32.glDeleteVertexArrays(1, intArrayOf(vao), 0)
            }
        }

        private val threadSharedResources = ThreadLocal<SharedResources?>()

        // 顶点着色器（通用，支持正交投影切换）
        private val VERTEX_SHADER_CODE = """
            #version 320 es

            layout(location = 0) in vec4 vPosition;
            uniform mat4 uModelMatrix;
            uniform mat4 uProjectionMatrix;
            uniform float uCompensationX;
            uniform float uCompensationY;
            out vec2 vUV;

            void main() {
                // 应用补偿缩放（使图层在投影后充满屏幕）
                vec4 scaledPos = vec4(
                    vPosition.x * uCompensationX,
                    vPosition.y * uCompensationY,
                    vPosition.z,
                    vPosition.w
                );
                gl_Position = uProjectionMatrix * uModelMatrix * scaledPos;
                vUV = vPosition.xy;
            }
        """.trimIndent()

        // 颜色Pass片段着色器（单输出：预乘Alpha颜色）
        private val COLOR_FRAGMENT_SHADER_CODE = """
            #version 320 es
            precision mediump float;

            in vec2 vUV;
            uniform vec3 uCircleColor;
            uniform float uCircleRadius;

            out vec4 fragColor;

            void main() {
                vec2 uv = vUV;
                float dist = length(uv);
                float circle = 1.0 - smoothstep(uCircleRadius - 0.01, uCircleRadius + 0.01, dist);
                
                //  裁剪掉圆形外部区域
                if (circle < 0.001) {
                    discard;
                }

                // 预乘Alpha颜色输出
                vec3 premultipliedColor = uCircleColor * circle;
                fragColor = vec4(premultipliedColor, circle);
            }
        """.trimIndent()

        // 亮度Pass片段着色器（修复版本）
        private val BRIGHTNESS_FRAGMENT_SHADER_CODE = """
            #version 320 es
            precision mediump float;

            in vec2 vUV;
            uniform vec3 uCircleColor;
            uniform float uCircleRadius;
            uniform float uGlowIntensity;
            uniform float uBrightThreshold;

            out vec4 fragColor;

            void main() {
                vec2 uv = vUV;
                float dist = length(uv);
                float circle = 1.0 - smoothstep(uCircleRadius - 0.01, uCircleRadius + 0.01, dist);

                // 添加扩展的辉光衰减区域（让光晕能够向外扩散）
                // glowRadius 是圆形半径的1.5倍，提供充足的衰减空间
                float glowRadius = uCircleRadius * 1.5;
                float glow = 1.0 - smoothstep(uCircleRadius, glowRadius, dist);

                // 计算亮度（使用原始颜色）
                float brightness = dot(uCircleColor, vec3(0.299, 0.587, 0.114));

                // 在亮度通道中使用 glow（扩展区域），而不是 circle（圆形边界）
                // 这样圆形外部会有渐变的亮度值，模糊可以将其扩散成光晕
                if (brightness > uBrightThreshold && glow > 0.01) {
                    fragColor = vec4(uCircleColor * uGlowIntensity * glow, glow);
                } else {
                    discard;
                }
            }
        """.trimIndent()

        /**
         * 初始化共享资源
         */
        private fun getOrCreateSharedResources(): SharedResources {
            val currentHandle = GlContextUtils.currentEglContextHandle()

            val cached = threadSharedResources.get()
            if (cached != null && cached.eglContextHandle == currentHandle) {
                return cached
            }

            // 同一线程如果发生 EGLContext 变化：
            // - 不要在新 EGLContext 中尝试删除旧 EGLContext 的 program/vao/vbo（可能触发 GL 错误）。
            // - 直接丢弃旧引用，在新上下文中重建即可。

            val colorProgram = RenderUtils.createProgram(VERTEX_SHADER_CODE, COLOR_FRAGMENT_SHADER_CODE)
            val color = ColorPassResources(
                program = colorProgram,
                modelMatrixHandle = GLES32.glGetUniformLocation(colorProgram, "uModelMatrix"),
                projectionMatrixHandle = GLES32.glGetUniformLocation(colorProgram, "uProjectionMatrix"),
                circleColorHandle = GLES32.glGetUniformLocation(colorProgram, "uCircleColor"),
                circleRadiusHandle = GLES32.glGetUniformLocation(colorProgram, "uCircleRadius"),
                compensationXHandle = GLES32.glGetUniformLocation(colorProgram, "uCompensationX"),
                compensationYHandle = GLES32.glGetUniformLocation(colorProgram, "uCompensationY")
            )

            val brightnessProgram = RenderUtils.createProgram(VERTEX_SHADER_CODE, BRIGHTNESS_FRAGMENT_SHADER_CODE)
            val brightness = BrightnessPassResources(
                program = brightnessProgram,
                modelMatrixHandle = GLES32.glGetUniformLocation(brightnessProgram, "uModelMatrix"),
                projectionMatrixHandle = GLES32.glGetUniformLocation(brightnessProgram, "uProjectionMatrix"),
                circleColorHandle = GLES32.glGetUniformLocation(brightnessProgram, "uCircleColor"),
                circleRadiusHandle = GLES32.glGetUniformLocation(brightnessProgram, "uCircleRadius"),
                glowIntensityHandle = GLES32.glGetUniformLocation(brightnessProgram, "uGlowIntensity"),
                brightThresholdHandle = GLES32.glGetUniformLocation(brightnessProgram, "uBrightThreshold"),
                compensationXHandle = GLES32.glGetUniformLocation(brightnessProgram, "uCompensationX"),
                compensationYHandle = GLES32.glGetUniformLocation(brightnessProgram, "uCompensationY")
            )

            val vertexBuffer = ByteBuffer.allocateDirect(QUAD_COORDS.size * 4)
                .order(ByteOrder.nativeOrder())
                .asFloatBuffer()
                .apply {
                    put(QUAD_COORDS)
                    position(0)
                }

            val vbos = IntArray(1)
            GLES32.glGenBuffers(1, vbos, 0)
            val vbo = vbos[0]

            GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, vbo)
            GLES32.glBufferData(
                GLES32.GL_ARRAY_BUFFER,
                QUAD_COORDS.size * 4,
                vertexBuffer,
                GLES32.GL_STATIC_DRAW
            )

            val vaos = IntArray(1)
            GLES32.glGenVertexArrays(1, vaos, 0)
            val vao = vaos[0]

            GLES32.glBindVertexArray(vao)
            GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, vbo)
            GLES32.glEnableVertexAttribArray(POSITION_ATTR_LOCATION)
            GLES32.glVertexAttribPointer(POSITION_ATTR_LOCATION, 2, GLES32.GL_FLOAT, false, 0, 0)

            GLES32.glBindVertexArray(0)
            GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, 0)

            val created = SharedResources(
                eglContextHandle = currentHandle,
                vbo = vbo,
                vao = vao,
                color = color,
                brightness = brightness
            )

            threadSharedResources.set(created)
            Log.i("BloomCircleLayer", "已初始化 BloomCircleLayer 共享资源（按 GLThread/EGLContext 隔离）")

            return created
        }

        /**
         * 设置全局亮度阈值（所有 BloomCircleLayer 实例共享）
         * 此方法应在亮度Pass渲染前调用（例如在 BloomRenderer.beginBrightnessPass() 中）
         *
         * @param threshold 亮度阈值 (0.0-1.0)，高于此值的区域将产生辉光
         */
        fun setGlobalBrightThreshold(threshold: Float) {
            // 只设置静态变量，不涉及OpenGL状态切换
            globalBrightThreshold = threshold.coerceIn(0.0f, 1.0f)
        }

        /**
         * 释放共享资源
         */
        fun releaseSharedResources() {
            // 说明：共享资源已改为 ThreadLocal，这里仅释放当前线程那一份，保留接口兼容性。
            val currentHandle = GlContextUtils.currentEglContextHandle()

            val cached = threadSharedResources.get()
            if (cached != null && cached.eglContextHandle == currentHandle) {
                cached.release()
            }
            threadSharedResources.remove()
        }
    }

    // 实例资源
    private val modelMatrix = FloatArray(16)
    private var radius: Float = 1.0f

    /**
     * 是否需要亮度Pass（辉光图层需要）
     */
    override val needsBrightnessPass: Boolean = true

    override fun initialize() {
        getOrCreateSharedResources()
    }

    /**
     * 绘制颜色Pass（预乘Alpha混合）
     */
    override fun drawColorPass(
        projectionMatrix: FloatArray,
        offsetX: Float,
        offsetY: Float,
        rotationAngle: Float,
        rotationAxis: FloatArray
    ) {
        // ==================== 正交投影统一使用 ====================
        // 计算实际旋转角度
        val actualAngle = if (rotationFactor > 0.001f) rotationAngle * rotationFactor else 0f

        // 正交投影：补偿因子直接为 aspectRatio 和 1.0
        val compensationX = aspectRatio
        val compensationY = 1.0f

        // 计算实际圆形半径（考虑辉光扩展1.5倍）
        val glowRadius = radius * 1.5f

        // 计算最大允许偏移（确保圆形不超出NDC范围[-1, 1]）
        val maxAllowedOffset = if (glowRadius >= 1.0f) {
            0.0f  // 圆形太大，不允许移动
        } else {
            1.0f - glowRadius  // 在剩余空间内移动
        }

        // 应用parallax因子并限制范围，防止圆形被裁剪
        val layerOffsetX = (offsetX * parallaxFactor).coerceIn(-maxAllowedOffset, maxAllowedOffset)
        val layerOffsetY = (offsetY * parallaxFactor).coerceIn(-maxAllowedOffset, maxAllowedOffset)

        val shared = getOrCreateSharedResources()

        GLES32.glUseProgram(shared.color.program)
        GLES32.glBindVertexArray(shared.vao)

        // 传递补偿缩放参数
        GLES32.glUniform1f(shared.color.compensationXHandle, compensationX)
        GLES32.glUniform1f(shared.color.compensationYHandle, compensationY)

        // 创建组合模型矩阵（平移 + 旋转）
        // 正交投影模式：直接使用baseZ作为Z坐标（避免Z-fighting）
        RenderUtils.createTransformMatrix(
            layerOffsetX, layerOffsetY, baseZ,
            actualAngle, rotationAxis, 1.0f  // rotationFactor已在actualAngle中应用
        ).copyInto(modelMatrix)

        GLES32.glUniformMatrix4fv(shared.color.modelMatrixHandle, 1, false, modelMatrix, 0)

        // 传递投影矩阵（统一使用正交投影）
        GLES32.glUniformMatrix4fv(shared.color.projectionMatrixHandle, 1, false, projectionMatrix, 0)

        // 传递颜色
        GLES32.glUniform3fv(shared.color.circleColorHandle, 1, color, 0)

        // 传递半径
        GLES32.glUniform1f(shared.color.circleRadiusHandle, radius)

        // 绘制
        GLES32.glDrawArrays(GLES32.GL_TRIANGLES, 0, 6)

        GLES32.glBindVertexArray(0)
    }

    /**
     * 绘制亮度Pass（加法混合）
     */
    override fun drawBrightnessPass(
        projectionMatrix: FloatArray,
        offsetX: Float,
        offsetY: Float,
        rotationAngle: Float,
        rotationAxis: FloatArray
    ) {
        // ==================== 正交投影统一使用 ====================
        // 计算实际旋转角度
        val actualAngle = if (rotationFactor > 0.001f) rotationAngle * rotationFactor else 0f

        // 正交投影：补偿因子直接为 aspectRatio 和 1.0
        val compensationX = aspectRatio
        val compensationY = 1.0f

        // 计算实际圆形半径（考虑辉光扩展1.5倍）
        val glowRadius = radius * 1.5f

        // 计算最大允许偏移（确保圆形不超出NDC范围[-1, 1]）
        val maxAllowedOffset = if (glowRadius >= 1.0f) {
            0.0f  // 圆形太大，不允许移动
        } else {
            1.0f - glowRadius  // 在剩余空间内移动
        }

        // 应用parallax因子并限制范围，防止圆形被裁剪
        val layerOffsetX = (offsetX * parallaxFactor).coerceIn(-maxAllowedOffset, maxAllowedOffset)
        val layerOffsetY = (offsetY * parallaxFactor).coerceIn(-maxAllowedOffset, maxAllowedOffset)

        val shared = getOrCreateSharedResources()

        GLES32.glUseProgram(shared.brightness.program)
        GLES32.glBindVertexArray(shared.vao)

        // 传递补偿缩放参数
        GLES32.glUniform1f(shared.brightness.compensationXHandle, compensationX)
        GLES32.glUniform1f(shared.brightness.compensationYHandle, compensationY)

        // 创建组合模型矩阵（平移 + 旋转）
        // 正交投影模式：直接使用baseZ作为Z坐标（避免Z-fighting）
        RenderUtils.createTransformMatrix(
            layerOffsetX, layerOffsetY, baseZ,
            actualAngle, rotationAxis, 1.0f  // rotationFactor已在actualAngle中应用
        ).copyInto(modelMatrix)

        GLES32.glUniformMatrix4fv(shared.brightness.modelMatrixHandle, 1, false, modelMatrix, 0)

        // 传递投影矩阵（统一使用正交投影）
        GLES32.glUniformMatrix4fv(shared.brightness.projectionMatrixHandle, 1, false, projectionMatrix, 0)

        // 传递颜色
        GLES32.glUniform3fv(shared.brightness.circleColorHandle, 1, color, 0)

        // 传递半径
        GLES32.glUniform1f(shared.brightness.circleRadiusHandle, radius)

        // 传递发光强度
        GLES32.glUniform1f(shared.brightness.glowIntensityHandle, glowIntensity)

        // 传递亮度阈值（从静态变量读取）
        GLES32.glUniform1f(shared.brightness.brightThresholdHandle, globalBrightThreshold)

        // 绘制
        GLES32.glDrawArrays(GLES32.GL_TRIANGLES, 0, 6)

        GLES32.glBindVertexArray(0)
    }

    override fun release() {
        // 共享资源由 releaseSharedResources() 统一管理
    }

    override fun setAspectRatio(ratio: Float) {
        super.setAspectRatio(ratio)
        // 计算圆形半径
        radius = RenderUtils.calculateCircleRadius(baseZ, ratio, radiusScale)
    }
}
