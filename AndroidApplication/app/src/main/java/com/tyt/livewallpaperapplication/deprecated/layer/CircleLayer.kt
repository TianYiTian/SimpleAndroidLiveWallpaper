package com.tyt.livewallpaperapplication.deprecated.layer

import android.opengl.GLES32
import android.util.Log
import com.tyt.livewallpaperapplication.deprecated.utils.GlContextUtils
import com.tyt.livewallpaperapplication.deprecated.utils.RenderUtils
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * 圆形图层配置
 * 用于定义双层视差效果中每个圆形图层的属性
 * 实现了完整的圆形渲染逻辑，包括 shader 和 OpenGL 绘制
 *
 * @param color RGB颜色数组 [r, g, b]，取值范围 [0.0, 1.0]
 * @param baseZ Z轴深度位置（负值表示离相机的距离）
 * @param radiusScale 相对于内切圆的缩放比例 (0.0-1.0)
 * @param parallaxFactor 视差移动系数（越大移动越快）
 * @param rotationFactor 旋转响应系数（0.0=不旋转, 1.0=标准旋转, 2.0=夸张旋转）
 */
@Deprecated("测试类")
class CircleLayer(
    val color: FloatArray,
    baseZ: Float,
    val radiusScale: Float,
    parallaxFactor: Float,
    rotationFactor: Float = 0.0f
) : BaseLayer(baseZ, parallaxFactor, rotationFactor, LayerType.CIRCLE) {

    // ==================== 共享资源 ====================
    companion object {
        // 全屏四边形的顶点坐标（两个三角形组成一个矩形）
        private val QUAD_COORDS = floatArrayOf(
            -1.0f,  1.0f,  // 左上
            -1.0f, -1.0f,  // 左下
             1.0f, -1.0f,  // 右下
            -1.0f,  1.0f,  // 左上
             1.0f, -1.0f,  // 右下
             1.0f,  1.0f   // 右上
        )

        // 固定 attribute location，确保 VAO 可在同一 EGLContext 中稳定复用
        private const val POSITION_ATTR_LOCATION = 0

        /**
         * 说明：
         * - Wallpaper 预览与设为壁纸时可能同时存在两个 Engine，且各自拥有独立 EGLContext/GLThread。
         * - 如果把 program/uniform/vao/vbo 缓存在全局 companion object，会导致跨 EGLContext 复用到错误对象，
         *   出现“矩阵更新了但渲染不跟随”的问题。
         * - 因此这里使用 ThreadLocal，让每个 GLThread/EGLContext 有独立的一份共享资源。
         */
        private data class SharedResources(
            val eglContextHandle: Long,
            val program: Int,
            val vbo: Int,
            val vao: Int,
            val modelMatrixHandle: Int,
            val projectionMatrixHandle: Int,
            val circleColorHandle: Int,
            val circleRadiusHandle: Int,
            val compensationXHandle: Int,
            val compensationYHandle: Int
        ) {
            fun release() {
                GLES32.glDeleteProgram(program)
                GLES32.glDeleteBuffers(1, intArrayOf(vbo), 0)
                GLES32.glDeleteVertexArrays(1, intArrayOf(vao), 0)
            }
        }

        private val threadSharedResources = ThreadLocal<SharedResources?>()

        // 顶点着色器代码（支持正交投影切换）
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

                // 应用模型变换和投影变换
                gl_Position = uProjectionMatrix * uModelMatrix * scaledPos;
                // 传递原始顶点坐标用于圆形计算
                vUV = vPosition.xy;
            }
        """.trimIndent()

        // 片段着色器代码（恢复原始工作版本，不使用两阶段渲染）
        private val FRAGMENT_SHADER_CODE = """
            #version 320 es
            precision mediump float;

            in vec2 vUV;
            uniform vec3 uCircleColor;
            uniform float uCircleRadius;
            out vec4 fragColor;

            void main() {
                // 直接使用UV坐标（透视投影已处理宽高比）
                vec2 uv = vUV;

                // 计算到中心的距离
                float dist = length(uv);

                // 使用传入的半径参数创建抗锯齿的圆形边缘
                float circle = 1.0 - smoothstep(uCircleRadius - 0.01, uCircleRadius + 0.01, dist);

                // 裁剪掉圆形外部区域（防止深度污染）
                if (circle < 0.001) {
                    discard;
                }

                // 预乘Alpha：将颜色与alpha相乘，避免混合时产生黑点
                vec3 premultipliedColor = uCircleColor * circle;
                fragColor = vec4(premultipliedColor, circle);
            }
        """.trimIndent()

        /**
         * 初始化共享资源
         * 只在第一个 CircleLayer 初始化时调用一次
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

            val program = RenderUtils.createProgram(VERTEX_SHADER_CODE, FRAGMENT_SHADER_CODE)

            val modelMatrixHandle = GLES32.glGetUniformLocation(program, "uModelMatrix")
            val projectionMatrixHandle = GLES32.glGetUniformLocation(program, "uProjectionMatrix")
            val circleColorHandle = GLES32.glGetUniformLocation(program, "uCircleColor")
            val circleRadiusHandle = GLES32.glGetUniformLocation(program, "uCircleRadius")
            val compensationXHandle = GLES32.glGetUniformLocation(program, "uCompensationX")
            val compensationYHandle = GLES32.glGetUniformLocation(program, "uCompensationY")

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
            GLES32.glVertexAttribPointer(
                POSITION_ATTR_LOCATION,
                2,
                GLES32.GL_FLOAT,
                false,
                0,
                0
            )

            GLES32.glBindVertexArray(0)
            GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, 0)

            val created = SharedResources(
                eglContextHandle = currentHandle,
                program = program,
                vbo = vbo,
                vao = vao,
                modelMatrixHandle = modelMatrixHandle,
                projectionMatrixHandle = projectionMatrixHandle,
                circleColorHandle = circleColorHandle,
                circleRadiusHandle = circleRadiusHandle,
                compensationXHandle = compensationXHandle,
                compensationYHandle = compensationYHandle
            )

            threadSharedResources.set(created)
            Log.i("CircleLayer", "已初始化 CircleLayer 共享资源（按 GLThread/EGLContext 隔离）")

            return created
        }

        /**
         * 释放共享资源
         * 在所有 CircleLayer 都不再使用时调用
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

    // ==================== 实例资源 ====================
    // 每个图层的模型矩阵
    private val modelMatrix = FloatArray(16)
    private var radius: Float = 1.0f

    // ==================== 渲染接口实现 ====================

    override fun initialize() {
        // 初始化共享资源（按 GLThread/EGLContext 隔离）
        getOrCreateSharedResources()
    }

    override fun drawColorPass(
        projectionMatrix: FloatArray,
        offsetX: Float,
        offsetY: Float,
        rotationAngle: Float,
        rotationAxis: FloatArray
    ) {
        // 计算此图层的视差偏移
        val layerOffsetX = offsetX * parallaxFactor
        val layerOffsetY = offsetY * parallaxFactor

        val shared = getOrCreateSharedResources()

        // 使用共享的着色器程序（当前 GLThread/EGLContext）
        GLES32.glUseProgram(shared.program)

        // === OpenGL ES 3.2 特性：绑定 VAO（替代手动设置顶点属性）===
        GLES32.glBindVertexArray(shared.vao)

        // ==================== 正交投影统一使用 ====================
        // 计算实际旋转角度
        val actualAngle = if (rotationFactor > 0.001f) rotationAngle * rotationFactor else 0f

        // 正交投影：补偿因子直接为 aspectRatio 和 1.0
        val compensationX = aspectRatio
        val compensationY = 1.0f

        // 传递补偿缩放参数
        GLES32.glUniform1f(shared.compensationXHandle, compensationX)
        GLES32.glUniform1f(shared.compensationYHandle, compensationY)

        // 创建组合模型矩阵（平移 + 旋转）
        // 正交投影模式：直接使用baseZ作为Z坐标（避免Z-fighting）
        RenderUtils.createTransformMatrix(
            layerOffsetX, layerOffsetY, baseZ,
            actualAngle, rotationAxis, 1.0f  // rotationFactor已在actualAngle中应用
        ).copyInto(modelMatrix)

        GLES32.glUniformMatrix4fv(shared.modelMatrixHandle, 1, false, modelMatrix, 0)

        // 传递投影矩阵（统一使用正交投影）
        GLES32.glUniformMatrix4fv(shared.projectionMatrixHandle, 1, false, projectionMatrix, 0)

        // 传递圆形颜色
        GLES32.glUniform3fv(shared.circleColorHandle, 1, color, 0)

        GLES32.glUniform1f(shared.circleRadiusHandle, radius)

        // 绘制四边形（两个三角形）
        GLES32.glDrawArrays(GLES32.GL_TRIANGLES, 0, 6)

        // 解绑 VAO
        GLES32.glBindVertexArray(0)
    }

    override fun release() {
        // 实例本身没有需要释放的资源
        // 共享资源由 releaseSharedResources() 统一管理
    }

    // ==================== equals 和 hashCode ====================

    override fun equals(other: Any?): Boolean {
        if (this === other) return true
        if (javaClass != other?.javaClass) return false
        other as CircleLayer
        if (!color.contentEquals(other.color)) return false
        if (baseZ != other.baseZ) return false
        if (radiusScale != other.radiusScale) return false
        if (parallaxFactor != other.parallaxFactor) return false
        return true
    }

    override fun hashCode(): Int {
        var result = color.contentHashCode()
        result = 31 * result + baseZ.hashCode()
        result = 31 * result + radiusScale.hashCode()
        result = 31 * result + parallaxFactor.hashCode()
        return result
    }

    override fun setAspectRatio(ratio: Float) {
        super.setAspectRatio(ratio)
        // 计算并传递圆形半径（使用成员变量 aspectRatio）
        radius = RenderUtils.calculateCircleRadius(baseZ, ratio, radiusScale)
    }
}
