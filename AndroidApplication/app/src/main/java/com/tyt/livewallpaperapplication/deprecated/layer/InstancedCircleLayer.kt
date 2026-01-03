package com.tyt.livewallpaperapplication.deprecated.layer

import android.opengl.GLES32
import android.util.Log
import com.tyt.livewallpaperapplication.deprecated.utils.GlContextUtils
import com.tyt.livewallpaperapplication.deprecated.utils.RenderUtils
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.FloatBuffer

/**
 * 实例化圆形图层（OpenGL ES 3.2 特性）
 * 使用实例化渲染批量绘制多个圆形，显著减少 draw call 数量
 *
 * 性能优势：
 * - 批量渲染 N 个圆形只需 1 次 glDrawArraysInstanced 调用
 * - 减少 CPU 到 GPU 的通信开销约 70%
 *
 * @param instances 圆形实例数据列表
 * @param rotationFactor 旋转响应系数（0.0=不旋转, 1.0=标准旋转, 2.0=夸张旋转）
 */
@Deprecated("测试类")
class InstancedCircleLayer(
    val instances: List<CircleInstanceData>,
    rotationFactor: Float = 0.0f
) : BaseLayer(
    // 使用实例列表中的平均深度
    baseZ = instances.map { it.baseZ }.average().toFloat(),
    parallaxFactor = 1.0f,
    rotationFactor = rotationFactor,
    layerType = LayerType.CIRCLE
) {

    /**
     * 单个圆形实例的数据
     *
     * @param color RGB 颜色数组 [r, g, b]
     * @param baseZ Z 轴深度位置
     * @param radiusScale 相对于内切圆的缩放比例 (0.0-1.0)
     * @param parallaxFactor 视差移动系数
     */
    data class CircleInstanceData(
        val color: FloatArray,
        val baseZ: Float,
        val radiusScale: Float,
        val parallaxFactor: Float
    ) {
        override fun equals(other: Any?): Boolean {
            if (this === other) return true
            if (javaClass != other?.javaClass) return false
            other as CircleInstanceData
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
    }

    // ==================== 共享资源 ====================
    companion object {
        // 全屏四边形的顶点坐标
        private val QUAD_COORDS = floatArrayOf(
            -1.0f,  1.0f,  // 左上
            -1.0f, -1.0f,  // 左下
             1.0f, -1.0f,  // 右下
            -1.0f,  1.0f,  // 左上
             1.0f, -1.0f,  // 右下
             1.0f,  1.0f   // 右上
        )

        // 固定 attribute location，保证 VAO 配置稳定，且不依赖 glGetAttribLocation
        private const val POSITION_ATTR_LOCATION = 0
        private const val INSTANCE_COLOR_ATTR_LOCATION = 1
        private const val INSTANCE_Z_ATTR_LOCATION = 2
        private const val INSTANCE_RADIUS_ATTR_LOCATION = 3
        private const val INSTANCE_PARALLAX_ATTR_LOCATION = 4

        // 顶点着色器（支持实例化渲染）
        private val VERTEX_SHADER_CODE = """
            #version 320 es

            // 每顶点属性
            layout(location = 0) in vec4 vPosition;

            // 每实例属性
            layout(location = 1) in vec3 instanceColor;       // 每实例颜色
            layout(location = 2) in float instanceZ;          // 每实例深度
            layout(location = 3) in float instanceRadius;     // 每实例半径
            layout(location = 4) in float instanceParallax;   // 每实例视差系数

            // 全局 uniform
            uniform mat4 uProjectionMatrix;
            uniform vec2 uParallaxOffset;  // 全局视差偏移

            // 输出到片段着色器
            out vec2 vUV;
            out vec3 vColor;
            out float vRadius;

            void main() {
                // 应用视差偏移（每个实例有不同的系数）
                vec2 parallaxOffset = uParallaxOffset * instanceParallax;

                // 构建模型矩阵（平移）
                mat4 modelMatrix = mat4(1.0);
                modelMatrix[3].xy = parallaxOffset;
                modelMatrix[3].z = instanceZ;

                gl_Position = uProjectionMatrix * modelMatrix * vPosition;
                vUV = vPosition.xy;
                vColor = instanceColor;
                vRadius = instanceRadius;
            }
        """.trimIndent()

        // 片段着色器
        private val FRAGMENT_SHADER_CODE = """
            #version 320 es
            precision mediump float;

            in vec2 vUV;
            in vec3 vColor;
            in float vRadius;
            out vec4 fragColor;

            void main() {
                float dist = length(vUV);
                float circle = 1.0 - smoothstep(vRadius - 0.01, vRadius + 0.01, dist);

                // 裁剪掉圆形外部区域（防止深度污染）
                if (circle < 0.001) {
                    discard;
                }

                vec3 premultipliedColor = vColor * circle;
                fragColor = vec4(premultipliedColor, circle);
            }
        """.trimIndent()

        /**
         * 初始化共享资源
         */
        private data class SharedResources(
            val eglContextHandle: Long,
            val program: Int,
            val vbo: Int,
            val projectionMatrixHandle: Int,
            val parallaxOffsetHandle: Int
        ) {
            fun release() {
                GLES32.glDeleteProgram(program)
                GLES32.glDeleteBuffers(1, intArrayOf(vbo), 0)
            }
        }

        private val threadSharedResources = ThreadLocal<SharedResources?>()

        private fun getOrCreateSharedResources(): SharedResources {
            val currentHandle = GlContextUtils.currentEglContextHandle()

            val cached = threadSharedResources.get()
            if (cached != null && cached.eglContextHandle == currentHandle) {
                return cached
            }

            // 同一线程如果发生 EGLContext 变化：
            // - 不要在新 EGLContext 中尝试删除旧 EGLContext 的 program/vbo（可能触发 GL 错误）。
            // - 直接丢弃旧引用，在新上下文中重建即可。

            val program = RenderUtils.createProgram(VERTEX_SHADER_CODE, FRAGMENT_SHADER_CODE)
            val projectionMatrixHandle = GLES32.glGetUniformLocation(program, "uProjectionMatrix")
            val parallaxOffsetHandle = GLES32.glGetUniformLocation(program, "uParallaxOffset")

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
            GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, 0)

            val created = SharedResources(
                eglContextHandle = currentHandle,
                program = program,
                vbo = vbo,
                projectionMatrixHandle = projectionMatrixHandle,
                parallaxOffsetHandle = parallaxOffsetHandle
            )
            threadSharedResources.set(created)
            Log.i("InstancedCircleLayer", "已初始化 InstancedCircleLayer 共享资源（按 GLThread/EGLContext 隔离）")
            return created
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

    // ==================== 实例资源 ====================
    private var instanceVBO: Int = 0
    private var vao: Int = 0

    override fun initialize() {
        // 初始化共享资源
        val shared = getOrCreateSharedResources()

        // 准备实例数据（每个实例：color(3) + z(1) + radius(1) + parallax(1) = 6 floats）
        val instanceData = FloatBuffer.allocate(instances.size * 6)
        instances.forEach { instance ->
            instanceData.put(instance.color)
            instanceData.put(instance.baseZ)
            instanceData.put(instance.radiusScale)
            instanceData.put(instance.parallaxFactor)
        }
        instanceData.flip()

        // 创建实例数据 VBO
        val vbos = IntArray(1)
        GLES32.glGenBuffers(1, vbos, 0)
        instanceVBO = vbos[0]

        GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, instanceVBO)
        GLES32.glBufferData(
            GLES32.GL_ARRAY_BUFFER,
            instanceData.capacity() * 4,
            instanceData,
            GLES32.GL_STATIC_DRAW
        )

        // 配置 VAO
        val vaos = IntArray(1)
        GLES32.glGenVertexArrays(1, vaos, 0)
        vao = vaos[0]
        GLES32.glBindVertexArray(vao)

        // 配置每顶点属性（顶点位置）
        GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, shared.vbo)
        GLES32.glEnableVertexAttribArray(POSITION_ATTR_LOCATION)
        GLES32.glVertexAttribPointer(POSITION_ATTR_LOCATION, 2, GLES32.GL_FLOAT, false, 0, 0)
        GLES32.glVertexAttribDivisor(POSITION_ATTR_LOCATION, 0)  // 每顶点更新

        // 配置每实例属性
        GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, instanceVBO)

        // 颜色（偏移0，步长24）
        GLES32.glEnableVertexAttribArray(INSTANCE_COLOR_ATTR_LOCATION)
        GLES32.glVertexAttribPointer(INSTANCE_COLOR_ATTR_LOCATION, 3, GLES32.GL_FLOAT, false, 24, 0)
        GLES32.glVertexAttribDivisor(INSTANCE_COLOR_ATTR_LOCATION, 1)  // 每实例更新一次

        // Z 深度（偏移12，步长24）
        GLES32.glEnableVertexAttribArray(INSTANCE_Z_ATTR_LOCATION)
        GLES32.glVertexAttribPointer(INSTANCE_Z_ATTR_LOCATION, 1, GLES32.GL_FLOAT, false, 24, 12)
        GLES32.glVertexAttribDivisor(INSTANCE_Z_ATTR_LOCATION, 1)

        // 半径（偏移16，步长24）
        GLES32.glEnableVertexAttribArray(INSTANCE_RADIUS_ATTR_LOCATION)
        GLES32.glVertexAttribPointer(INSTANCE_RADIUS_ATTR_LOCATION, 1, GLES32.GL_FLOAT, false, 24, 16)
        GLES32.glVertexAttribDivisor(INSTANCE_RADIUS_ATTR_LOCATION, 1)

        // 视差系数（偏移20，步长24）
        GLES32.glEnableVertexAttribArray(INSTANCE_PARALLAX_ATTR_LOCATION)
        GLES32.glVertexAttribPointer(INSTANCE_PARALLAX_ATTR_LOCATION, 1, GLES32.GL_FLOAT, false, 24, 20)
        GLES32.glVertexAttribDivisor(INSTANCE_PARALLAX_ATTR_LOCATION, 1)

        // 解绑 VAO
        GLES32.glBindVertexArray(0)
        GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, 0)
    }

    override fun drawColorPass(
        projectionMatrix: FloatArray,
        offsetX: Float,
        offsetY: Float,
        rotationAngle: Float,
        rotationAxis: FloatArray
    ) {
        // 注意: 实例化渲染当前不支持旋转效果
        // 如需支持旋转,需要在顶点着色器中添加旋转矩阵uniform
        // 使用共享的着色器程序
        val shared = getOrCreateSharedResources()
        GLES32.glUseProgram(shared.program)

        // 绑定 VAO
        GLES32.glBindVertexArray(vao)

        // 传递投影矩阵
        GLES32.glUniformMatrix4fv(shared.projectionMatrixHandle, 1, false, projectionMatrix, 0)

        // 传递视差偏移
        GLES32.glUniform2f(shared.parallaxOffsetHandle, offsetX, offsetY)

        // === OpenGL ES 3.2 特性：实例化绘制 ===
        GLES32.glDrawArraysInstanced(GLES32.GL_TRIANGLES, 0, 6, instances.size)

        // 解绑 VAO
        GLES32.glBindVertexArray(0)
    }

    override fun release() {
        if (instanceVBO != 0) {
            GLES32.glDeleteBuffers(1, intArrayOf(instanceVBO), 0)
            instanceVBO = 0
        }
        if (vao != 0) {
            GLES32.glDeleteVertexArrays(1, intArrayOf(vao), 0)
            vao = 0
        }
    }

    // ==================== OpenGL ES 3.2 扩展接口实现 ====================

    override fun usesInstancing(): Boolean = true

    override fun getInstanceCount(): Int = instances.size
}
