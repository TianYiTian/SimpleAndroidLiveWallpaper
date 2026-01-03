package com.tyt.livewallpaperapplication.deprecated.layer

import android.opengl.GLES32
import android.util.Log
import com.tyt.livewallpaperapplication.deprecated.utils.GlContextUtils
import com.tyt.livewallpaperapplication.deprecated.utils.RenderUtils
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.random.Random

/**
 * 粒子系统图层（OpenGL ES 3.2 特性）
 * 使用计算着色器进行 GPU 并行物理模拟
 *
 * 特点：
 * - 支持数千个粒子的实时物理模拟
 * - 响应重力传感器数据
 * - 边界碰撞检测
 * - 粒子生命周期管理
 *
 * @param particleCount 粒子数量（推荐 1000-10000）
 * @param particleSize 粒子大小
 * @param particleColor 粒子颜色 RGB
 */
@Deprecated("测试类")
class ParticleLayer(
    private val particleCount: Int = 5000,
    private val particleSize: Float = 0.01f,
    private val particleColor: FloatArray = floatArrayOf(1.0f, 1.0f, 1.0f)
) : BaseLayer(
    baseZ = -1.0f,
    parallaxFactor = 0.0f,  // 粒子不使用视差
    rotationFactor = 0.0f,  // 粒子不使用旋转
    layerType = LayerType.PARTICLE
) {

    // ==================== 粒子数据结构 ====================
    // 每个粒子：position(2) + velocity(2) + lifetime(1) + size(1) = 6 floats = 24 bytes
    private val PARTICLE_STRIDE = 24

    // ==================== OpenGL 资源 ====================
    /**
     * 记录创建这些 OpenGL 资源时的 EGLContext 句柄，用于判断上下文切换。
     *
     * 说明：预览与壁纸模式可能存在两个 Engine，各自拥有独立 EGLContext。
     */
    private var eglContextHandle: Long = 0L

    private var computeProgram: Int = 0      // 计算着色器程序
    private var renderProgram: Int = 0       // 渲染着色器程序
    private var particleSSBO: Int = 0        // 粒子数据 SSBO
    private var particleVAO: Int = 0         // VAO

    // 计算着色器 uniform 句柄
    private var gravityHandle: Int = 0
    private var deltaTimeHandle: Int = 0
    private var screenBoundsHandle: Int = 0

    // 渲染着色器 uniform 句柄
    private var projectionMatrixHandleRender: Int = 0
    private var particleColorHandle: Int = 0

    // 时间追踪
    private var lastFrameTime: Long = System.nanoTime()

    companion object {
        // 计算着色器工作组大小
        private const val WORK_GROUP_SIZE = 256

        // 计算着色器代码
        private val COMPUTE_SHADER_CODE = """
            #version 320 es

            // 工作组大小：每次处理 256 个粒子
            layout(local_size_x = $WORK_GROUP_SIZE) in;

            // 粒子数据结构（与 Kotlin 端保持一致）
            struct Particle {
                vec2 position;      // 位置 (8 bytes)
                vec2 velocity;      // 速度 (8 bytes)
                float lifetime;     // 生命周期 (4 bytes)
                float size;         // 大小 (4 bytes)
            };

            // SSBO：粒子缓冲区
            layout(std430, binding = 0) buffer ParticleBuffer {
                Particle particles[];
            };

            // Uniform 输入
            uniform vec2 uGravity;          // 重力方向（来自传感器）
            uniform float uDeltaTime;       // 时间增量
            uniform vec2 uScreenBounds;     // 屏幕边界

            // 简单的伪随机数生成器
            float random(vec2 st) {
                return fract(sin(dot(st.xy, vec2(12.9898, 78.233))) * 43758.5453123);
            }

            void main() {
                // 获取当前粒子索引
                uint idx = gl_GlobalInvocationID.x;
                if (int(idx) >= particles.length()) return;

                // 读取粒子数据
                Particle p = particles[idx];

                // 物理更新
                p.velocity += uGravity * uDeltaTime;         // 应用重力
                p.position += p.velocity * uDeltaTime;       // 更新位置
                p.lifetime -= uDeltaTime;                    // 减少生命周期

                // 边界碰撞检测和反弹
                if (p.position.x < -uScreenBounds.x) {
                    p.position.x = -uScreenBounds.x;
                    p.velocity.x = abs(p.velocity.x) * 0.6;  // 反弹并损失能量
                } else if (p.position.x > uScreenBounds.x) {
                    p.position.x = uScreenBounds.x;
                    p.velocity.x = -abs(p.velocity.x) * 0.6;
                }

                if (p.position.y < -uScreenBounds.y) {
                    p.position.y = -uScreenBounds.y;
                    p.velocity.y = abs(p.velocity.y) * 0.6;
                } else if (p.position.y > uScreenBounds.y) {
                    p.position.y = uScreenBounds.y;
                    p.velocity.y = -abs(p.velocity.y) * 0.6;
                }

                // 粒子重生（当生命周期结束时）
                if (p.lifetime <= 0.0) {
                    // 使用粒子索引生成不同的随机位置
                    float seed = float(idx) * 0.1;
                    float randX = random(vec2(seed, 1.0)) * 2.0 - 1.0;
                    float randY = random(vec2(seed, 2.0)) * 0.5 + 0.5;

                    p.position = vec2(randX, randY);         // 从顶部随机位置重生
                    p.velocity = vec2(0.0, 0.0);             // 初始速度为0
                    p.lifetime = 10.0 + random(vec2(seed, 3.0)) * 10.0;  // 随机生命周期 10-20秒
                }

                // 写回粒子数据
                particles[idx] = p;
            }
        """.trimIndent()

        // 顶点着色器（渲染粒子）
        private val VERTEX_SHADER_CODE = """
            #version 320 es

            // 粒子数据结构
            struct Particle {
                vec2 position;
                vec2 velocity;
                float lifetime;
                float size;
            };

            // SSBO：粒子缓冲区（只读）
            layout(std430, binding = 0) readonly buffer ParticleBuffer {
                Particle particles[];
            };

            uniform mat4 uProjectionMatrix;

            // 输出到几何着色器或片段着色器
            out float vLifetime;
            out float vSize;

            void main() {
                // 使用顶点 ID 作为粒子索引
                uint particleIdx = uint(gl_VertexID);
                Particle p = particles[particleIdx];

                // 设置粒子位置
                gl_Position = uProjectionMatrix * vec4(p.position, -3.0, 1.0);
                gl_PointSize = p.size * 50.0;  // 粒子大小

                // 传递给片段着色器
                vLifetime = p.lifetime;
                vSize = p.size;
            }
        """.trimIndent()

        // 片段着色器（渲染粒子）
        private val FRAGMENT_SHADER_CODE = """
            #version 320 es
            precision mediump float;

            in float vLifetime;
            in float vSize;

            uniform vec3 uParticleColor;

            out vec4 fragColor;

            void main() {
                // 计算圆形形状（点精灵坐标 gl_PointCoord）
                vec2 coord = gl_PointCoord - vec2(0.5);
                float dist = length(coord);

                // 圆形抗锯齿
                float circle = 1.0 - smoothstep(0.4, 0.5, dist);

                // 根据生命周期调整透明度（淡入淡出）
                float alpha = circle;
                if (vLifetime < 1.0) {
                    alpha *= vLifetime;  // 即将消失时淡出
                }

                // 输出颜色
                fragColor = vec4(uParticleColor * alpha, alpha);
            }
        """.trimIndent()
    }

    override fun initialize() {
        val currentHandle = GlContextUtils.currentEglContextHandle()
        val alreadyInitialized = computeProgram != 0 ||
            renderProgram != 0 ||
            particleSSBO != 0 ||
            particleVAO != 0

        if (alreadyInitialized && eglContextHandle == currentHandle) {
            return
        }

        if (alreadyInitialized && eglContextHandle != currentHandle) {
            // EGLContext 已切换：不要在新上下文中删除旧上下文的 OpenGL 对象，直接丢弃引用并重建。
            Log.w("ParticleLayer", "检测到 EGLContext 切换，重建粒子 OpenGL 资源（丢弃旧句柄）")
            computeProgram = 0
            renderProgram = 0
            particleSSBO = 0
            particleVAO = 0
        }

        eglContextHandle = currentHandle

        // 创建计算着色器程序
        computeProgram = RenderUtils.createComputeProgram(COMPUTE_SHADER_CODE)

        // 获取计算着色器 uniform 句柄
        gravityHandle = GLES32.glGetUniformLocation(computeProgram, "uGravity")
        deltaTimeHandle = GLES32.glGetUniformLocation(computeProgram, "uDeltaTime")
        screenBoundsHandle = GLES32.glGetUniformLocation(computeProgram, "uScreenBounds")

        // 创建渲染着色器程序
        renderProgram = RenderUtils.createProgram(VERTEX_SHADER_CODE, FRAGMENT_SHADER_CODE)

        // 获取渲染着色器 uniform 句柄
        projectionMatrixHandleRender = GLES32.glGetUniformLocation(renderProgram, "uProjectionMatrix")
        particleColorHandle = GLES32.glGetUniformLocation(renderProgram, "uParticleColor")

        // 初始化粒子数据
        val particleData = initializeParticles()

        // 创建 SSBO
        val ssbos = IntArray(1)
        GLES32.glGenBuffers(1, ssbos, 0)
        particleSSBO = ssbos[0]

        GLES32.glBindBuffer(GLES32.GL_SHADER_STORAGE_BUFFER, particleSSBO)
        GLES32.glBufferData(
            GLES32.GL_SHADER_STORAGE_BUFFER,
            particleData.capacity(),
            particleData,
            GLES32.GL_DYNAMIC_DRAW
        )
        GLES32.glBindBufferBase(GLES32.GL_SHADER_STORAGE_BUFFER, 0, particleSSBO)
        GLES32.glBindBuffer(GLES32.GL_SHADER_STORAGE_BUFFER, 0)

        // 创建 VAO（用于渲染）
        val vaos = IntArray(1)
        GLES32.glGenVertexArrays(1, vaos, 0)
        particleVAO = vaos[0]

        Log.i("ParticleLayer", "初始化完成：$particleCount 个粒子")
    }

    /**
     * 初始化粒子数据
     */
    private fun initializeParticles(): ByteBuffer {
        val buffer = ByteBuffer.allocateDirect(particleCount * PARTICLE_STRIDE)
        buffer.order(ByteOrder.nativeOrder())

        for (i in 0 until particleCount) {
            // 随机位置
            val x = Random.nextFloat() * 2.0f - 1.0f  // [-1, 1]
            val y = Random.nextFloat() * 2.0f - 1.0f  // [-1, 1]
            buffer.putFloat(x)
            buffer.putFloat(y)

            // 初始速度为 0
            buffer.putFloat(0.0f)
            buffer.putFloat(0.0f)

            // 随机生命周期 5-15 秒
            buffer.putFloat(5.0f + Random.nextFloat() * 10.0f)

            // 粒子大小
            buffer.putFloat(particleSize)
        }

        buffer.flip()
        return buffer
    }

    /**
     * 更新粒子物理（在 draw 之前调用）
     */
    fun updateParticles(gravity: FloatArray) {
        // 计算时间增量
        val currentTime = System.nanoTime()
        val deltaTime = ((currentTime - lastFrameTime) / 1_000_000_000.0f).coerceAtMost(0.05f)
        lastFrameTime = currentTime

        // 使用计算着色器更新粒子
        GLES32.glUseProgram(computeProgram)

        // 设置 uniform
        GLES32.glUniform2f(gravityHandle, gravity[0] * 0.5f, -gravity[1] * 0.5f)
        GLES32.glUniform1f(deltaTimeHandle, deltaTime)
        GLES32.glUniform2f(screenBoundsHandle, 1.0f, 1.0f)

        // Dispatch 计算着色器
        val numGroups = (particleCount + WORK_GROUP_SIZE - 1) / WORK_GROUP_SIZE
        GLES32.glDispatchCompute(numGroups, 1, 1)

        // 等待计算完成
        GLES32.glMemoryBarrier(GLES32.GL_SHADER_STORAGE_BARRIER_BIT)
    }

    override fun drawColorPass(
        projectionMatrix: FloatArray,
        offsetX: Float,
        offsetY: Float,
        rotationAngle: Float,
        rotationAxis: FloatArray
    ) {
        // 粒子系统不应用旋转，忽略旋转参数
        // 使用渲染着色器
        GLES32.glUseProgram(renderProgram)

        // 绑定 VAO
        GLES32.glBindVertexArray(particleVAO)

        // 设置 uniform
        GLES32.glUniformMatrix4fv(projectionMatrixHandleRender, 1, false, projectionMatrix, 0)
        GLES32.glUniform3fv(particleColorHandle, 1, particleColor, 0)

        // 绘制粒子（使用点）
        GLES32.glDrawArrays(GLES32.GL_POINTS, 0, particleCount)

        // 解绑
        GLES32.glBindVertexArray(0)
    }

    override fun release() {
        val currentHandle = GlContextUtils.currentEglContextHandle()
        val canDelete = eglContextHandle != 0L && eglContextHandle == currentHandle

        if (!canDelete) {
            Log.w("ParticleLayer", "release 时 EGLContext 不匹配，仅清空引用避免跨上下文 glDelete")
        }

        if (computeProgram != 0) {
            if (canDelete) GLES32.glDeleteProgram(computeProgram)
            computeProgram = 0
        }
        if (renderProgram != 0) {
            if (canDelete) GLES32.glDeleteProgram(renderProgram)
            renderProgram = 0
        }
        if (particleSSBO != 0) {
            if (canDelete) GLES32.glDeleteBuffers(1, intArrayOf(particleSSBO), 0)
            particleSSBO = 0
        }
        if (particleVAO != 0) {
            if (canDelete) GLES32.glDeleteVertexArrays(1, intArrayOf(particleVAO), 0)
            particleVAO = 0
        }

        eglContextHandle = 0L
    }
}
