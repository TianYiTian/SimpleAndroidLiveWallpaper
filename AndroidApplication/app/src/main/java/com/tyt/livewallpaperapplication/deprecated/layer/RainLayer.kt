package com.tyt.livewallpaperapplication.deprecated.layer

import android.opengl.GLES32
import android.util.Log
import com.tyt.livewallpaperapplication.deprecated.renderer.PostRenderer
import com.tyt.livewallpaperapplication.deprecated.utils.GlContextUtils
import com.tyt.livewallpaperapplication.deprecated.utils.RenderUtils
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.max
import kotlin.math.sqrt
import kotlin.random.Random

/**
 * 玻璃附着雨滴层
 * 生成屏幕空间的雨滴法线+遮罩纹理，供 PostRenderer 做折射/扭曲
 *
 * 设计取舍：
 * - 只在 Post Pass 绘制，避免参与前期深度与亮度计算
 * - 简化的雨滴模型：圆形/轻微拉伸，法线近似球面，带平滑边缘
 * - CPU 维护少量雨滴实体，GPU 绘制到单独 FBO（RGBA：法线.xy/备用.z/遮罩.a）
 */
class RainLayer(
    baseZ: Float = 0f,
    private val maxDrops: Int = 48,
    private val radiusRangePx: Pair<Float, Float> = 12f to 28f,
    private val speedRangePx: Pair<Float, Float> = 120f to 320f,
    private val edgeSoftness: Float = 0.5f,       // 边缘软化（0-1，越大越柔和）
    private val renderScale: Float = 1.0f,        // 可降采样以省性能（0.5 / 0.75）
    private val stretchFactor: Float = 1.6f,      // 纵向拉伸倍数（>1表示拉长成雨滴）
    private val tailAlpha: Float = 0.25f          // 拖尾透明度（0-1，0为无拖尾）
) : BaseLayer(baseZ, 0f, 0f, LayerType.CUSTOM) {

    companion object {
        private const val TAG = "RainLayer"
        private const val POSITION_ATTR_LOCATION = 0
    }

    override val needsPostPass: Boolean = true

    // 雨滴数据
    private data class Drop(
        var x: Float,
        var y: Float,
        var radius: Float,
        var speed: Float
    )

    private val drops = mutableListOf<Drop>()
    private var screenWidth: Int = 0
    private var screenHeight: Int = 0
    private var lastTimeNanos: Long = System.nanoTime()

    // FBO & 纹理
    private var rainFbo: Int = 0
    private var rainTexture: Int = 0

    // 绘制资源
    /**
     * 记录创建这些 OpenGL 资源时的 EGLContext 句柄，用于判断上下文切换。
     *
     * 说明：预览与壁纸模式可能存在两个 Engine，各自拥有独立 EGLContext。
     */
    private var eglContextHandle: Long = 0L

    private var program: Int = 0
    private var quadVbo: Int = 0
    private var quadVao: Int = 0

    // uniform 句柄缓存（避免每帧反复 glGetUniformLocation）
    private var centerHandle: Int = -1
    private var radiusHandle: Int = -1
    private var softnessHandle: Int = -1
    private var stretchHandle: Int = -1
    private var tailHandle: Int = -1

    override fun initialize() {
        val currentHandle = GlContextUtils.currentEglContextHandle()
        val alreadyInitialized = program != 0 ||
            quadVbo != 0 ||
            quadVao != 0 ||
            rainFbo != 0 ||
            rainTexture != 0

        if (alreadyInitialized && eglContextHandle == currentHandle) {
            return
        }

        if (alreadyInitialized && eglContextHandle != currentHandle) {
            // EGLContext 已切换：不要在新上下文中删除旧上下文的 OpenGL 对象，直接丢弃引用并重建。
            Log.w(TAG, "检测到 EGLContext 切换，重建雨滴 OpenGL 资源（丢弃旧句柄）")
            program = 0
            quadVbo = 0
            quadVao = 0
            rainFbo = 0
            rainTexture = 0
            centerHandle = -1
            radiusHandle = -1
            softnessHandle = -1
            stretchHandle = -1
            tailHandle = -1
        }

        eglContextHandle = currentHandle
        createProgram()
        createQuad()
    }

    override fun onSurfaceSizeChanged(width: Int, height: Int) {
        screenWidth = max(1, (width * renderScale).toInt())
        screenHeight = max(1, (height * renderScale).toInt())
        recreateFbo()
        respawnDrops()
    }

    override fun drawColorPass(
        projectionMatrix: FloatArray,
        offsetX: Float,
        offsetY: Float,
        rotationAngle: Float,
        rotationAxis: FloatArray
    ) {
        // 雨滴不参与颜色Pass
    }

    override fun drawBrightnessPass(
        projectionMatrix: FloatArray,
        offsetX: Float,
        offsetY: Float,
        rotationAngle: Float,
        rotationAxis: FloatArray
    ) {
        // 雨滴不参与亮度Pass
    }

    override fun drawPostPass(postRenderer: PostRenderer) {
        if (rainFbo == 0 || rainTexture == 0 || program == 0) return
        updateDrops()

        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, rainFbo)
        GLES32.glViewport(0, 0, screenWidth, screenHeight)
        GLES32.glUseProgram(program)
        GLES32.glBindVertexArray(quadVao)
        GLES32.glDisable(GLES32.GL_DEPTH_TEST)
        GLES32.glDisable(GLES32.GL_BLEND)

        // 保存并恢复 clearColor，防止影响主场景清屏色
        val previousClearColor = FloatArray(4)
        GLES32.glGetFloatv(GLES32.GL_COLOR_CLEAR_VALUE, previousClearColor, 0)
        GLES32.glClearColor(0.5f, 0.5f, 1.0f, 0.0f) // 法线默认(0,0,1)，遮罩0
        GLES32.glClear(GLES32.GL_COLOR_BUFFER_BIT)

        for (drop in drops) {
            val centerNdc = toNdc(drop.x, drop.y)
            // 拉伸效果在 CPU 端实现：Y 方向乘以 stretchFactor
            val radiusNdc = floatArrayOf(
                drop.radius / screenWidth * 2f,
                drop.radius / screenHeight * 2f * stretchFactor
            )
            GLES32.glUniform2f(centerHandle, centerNdc[0], centerNdc[1])
            GLES32.glUniform2f(radiusHandle, radiusNdc[0], radiusNdc[1])
            GLES32.glUniform1f(softnessHandle, edgeSoftness) // 边缘平滑系数
            GLES32.glUniform1f(stretchHandle, stretchFactor)
            GLES32.glUniform1f(tailHandle, tailAlpha)

            GLES32.glDrawArrays(GLES32.GL_TRIANGLES, 0, 6)
        }

        GLES32.glBindVertexArray(0)
        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, 0)

        // 恢复清屏颜色，避免下一帧主场景被污染
        GLES32.glClearColor(previousClearColor[0], previousClearColor[1], previousClearColor[2], previousClearColor[3])
    }

    override fun release() {
        val currentHandle = GlContextUtils.currentEglContextHandle()
        val canDelete = eglContextHandle != 0L && eglContextHandle == currentHandle
        if (!canDelete) {
            Log.w(TAG, "release 时 EGLContext 不匹配，仅清空引用避免跨上下文 glDelete")
        }

        if (program != 0) {
            if (canDelete) GLES32.glDeleteProgram(program)
            program = 0
        }
        if (quadVbo != 0) {
            if (canDelete) GLES32.glDeleteBuffers(1, intArrayOf(quadVbo), 0)
            quadVbo = 0
        }
        if (quadVao != 0) {
            if (canDelete) GLES32.glDeleteVertexArrays(1, intArrayOf(quadVao), 0)
            quadVao = 0
        }
        if (rainFbo != 0) {
            if (canDelete) GLES32.glDeleteFramebuffers(1, intArrayOf(rainFbo), 0)
            rainFbo = 0
        }
        if (rainTexture != 0) {
            if (canDelete) GLES32.glDeleteTextures(1, intArrayOf(rainTexture), 0)
            rainTexture = 0
        }

        eglContextHandle = 0L
    }

    /**
     * 获取雨滴法线纹理句柄（RGBA：法线.xy/备用.z/遮罩.a）
     */
    fun getRainTexture(): Int = rainTexture

    // ==================== 内部实现 ====================

    private fun createProgram() {
	        val vertexShader = """
	            #version 320 es
	            layout(location = $POSITION_ATTR_LOCATION) in vec2 aPosition;
	            out vec2 vLocal;
	            uniform vec2 uCenter;
	            uniform vec2 uRadius;
	            void main() {
	                vLocal = aPosition; // [-1,1] 局部坐标
	                vec2 pos = aPosition * uRadius + uCenter;
	                gl_Position = vec4(pos, 0.0, 1.0);
	            }
        """.trimIndent()

	        val fragmentShader = """
	            #version 320 es
	            precision highp float;
	            in vec2 vLocal;
	            out vec4 fragColor;
	            uniform float uEdgeSoftness;
	            uniform float uStretch;
	            uniform float uTailAlpha;
            void main() {
                // y01: 0=底部, 1=顶部
                float y01 = clamp((vLocal.y + 1.0) * 0.5, 0.0, 1.0);

                // 水滴宽度函数 W(y01)
                // sqrt(1-y01)：底部圆润（类似半圆边缘）
                // (1-y01³)：顶部急剧收窄（形成针尖）
                // 两者相乘得到经典泪滴曲线
                float W = sqrt(1.0 - y01) * (1.0 - pow(y01, 3.0));

                // 【修复】shaped.y 直接使用 vLocal.y，拉伸效果通过 CPU 端 uRadius 实现
                // 这样 length(shaped) 的判定才能与 W 函数正确匹配
                vec2 shaped = vec2(vLocal.x / max(W, 0.001), vLocal.y);

                // 计算到原点的距离
                float r = length(shaped);

                // 边缘羽化
                float feather = mix(0.02, 0.18, clamp(uEdgeSoftness, 0.0, 1.0));
                float maskBody = 1.0 - smoothstep(1.0 - feather, 1.0, r);

                // 拖尾（保持原逻辑）
                float maskTail = 0.0;
                if (uTailAlpha > 0.001) {
                    float tailRegion = smoothstep(0.55, 1.0, y01);
                    float tailWidth = mix(0.42, 0.10, tailRegion);
                    float tailFeather = feather * 1.25;
                    float tailX = 1.0 - smoothstep(tailWidth, tailWidth + tailFeather, abs(vLocal.x));
                    float tailFade = 1.0 - smoothstep(0.92, 1.0, y01);
                    maskTail = tailRegion * tailX * tailFade * uTailAlpha;
                }

                float mask = max(maskBody, maskTail);
                if (mask <= 0.0001) {
                    discard;
                }

                // 法线计算
                vec2 outXY = vec2(0.5, 0.5);
                float outZ = 1.0;
                float fresnelCaustic = 0.0;
                if (maskBody > 0.0001) {
                    float z = sqrt(max(0.0, 1.0 - dot(shaped, shaped)));
                    // 压扁 z 分量，使法线更倾斜，增强折射效果
                    float flattenZ = z * 0.2;
                    // 非线性法线：边缘更陡峭，增强凸透镜感
                    vec2 nonlinearXY = sign(shaped.xy) * pow(abs(shaped.xy), vec2(0.7));
                    vec3 normal = normalize(vec3(nonlinearXY, max(flattenZ, 0.01)));
                    outXY = normal.xy * 0.5 + 0.5;
                    outZ = normal.z;

                    // 菲涅尔效应（简化版：用平方近似五次方）
                    float fresnel = (1.0 - normal.z) * (1.0 - normal.z);

                    // 只保留菲涅尔效果，移除焦散（避免产生竖线瑕疵）
                    fresnelCaustic = fresnel;

                    // 透明度调制：中心更透明，边缘更不透明
                    mask = maskBody * (0.4 + 0.6 * normal.z);
                }

                fragColor = vec4(outXY, fresnelCaustic, mask);
            }
	        """.trimIndent()

        program = RenderUtils.createProgram(vertexShader, fragmentShader)

        // 缓存 uniform 句柄，避免每帧 glGetUniformLocation
        centerHandle = GLES32.glGetUniformLocation(program, "uCenter")
        radiusHandle = GLES32.glGetUniformLocation(program, "uRadius")
        softnessHandle = GLES32.glGetUniformLocation(program, "uEdgeSoftness")
        stretchHandle = GLES32.glGetUniformLocation(program, "uStretch")
        tailHandle = GLES32.glGetUniformLocation(program, "uTailAlpha")
    }

    private fun createQuad() {
        val vertices = floatArrayOf(
            -1f,  1f,
            -1f, -1f,
             1f, -1f,
            -1f,  1f,
             1f, -1f,
             1f,  1f
        )
        val buffer = ByteBuffer.allocateDirect(vertices.size * 4)
        buffer.order(ByteOrder.nativeOrder())
        val floatBuffer = buffer.asFloatBuffer()
        floatBuffer.put(vertices)
        floatBuffer.position(0)

        val vbos = IntArray(1)
        GLES32.glGenBuffers(1, vbos, 0)
        quadVbo = vbos[0]

        GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, quadVbo)
        GLES32.glBufferData(GLES32.GL_ARRAY_BUFFER, vertices.size * 4, floatBuffer, GLES32.GL_STATIC_DRAW)

        val vaos = IntArray(1)
        GLES32.glGenVertexArrays(1, vaos, 0)
        quadVao = vaos[0]

        GLES32.glBindVertexArray(quadVao)
        GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, quadVbo)
        GLES32.glEnableVertexAttribArray(POSITION_ATTR_LOCATION)
        GLES32.glVertexAttribPointer(POSITION_ATTR_LOCATION, 2, GLES32.GL_FLOAT, false, 8, 0)

        GLES32.glBindVertexArray(0)
        GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, 0)
    }

    private fun recreateFbo() {
        val currentHandle = GlContextUtils.currentEglContextHandle()
        val canDelete = eglContextHandle != 0L && eglContextHandle == currentHandle
        if (!canDelete && (rainFbo != 0 || rainTexture != 0)) {
            Log.w(TAG, "recreateFbo 时 EGLContext 不匹配，仅丢弃旧 FBO/Texture 句柄避免跨上下文 glDelete")
        }

        if (rainFbo != 0) {
            if (canDelete) GLES32.glDeleteFramebuffers(1, intArrayOf(rainFbo), 0)
            rainFbo = 0
        }
        if (rainTexture != 0) {
            if (canDelete) GLES32.glDeleteTextures(1, intArrayOf(rainTexture), 0)
            rainTexture = 0
        }

        val textures = IntArray(1)
        GLES32.glGenTextures(1, textures, 0)
        rainTexture = textures[0]

        GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, rainTexture)
        GLES32.glTexImage2D(
            GLES32.GL_TEXTURE_2D, 0, GLES32.GL_RGBA,
            screenWidth, screenHeight, 0,
            GLES32.GL_RGBA, GLES32.GL_UNSIGNED_BYTE, null
        )
        GLES32.glTexParameteri(GLES32.GL_TEXTURE_2D, GLES32.GL_TEXTURE_MIN_FILTER, GLES32.GL_LINEAR)
        GLES32.glTexParameteri(GLES32.GL_TEXTURE_2D, GLES32.GL_TEXTURE_MAG_FILTER, GLES32.GL_LINEAR)
        GLES32.glTexParameteri(GLES32.GL_TEXTURE_2D, GLES32.GL_TEXTURE_WRAP_S, GLES32.GL_CLAMP_TO_EDGE)
        GLES32.glTexParameteri(GLES32.GL_TEXTURE_2D, GLES32.GL_TEXTURE_WRAP_T, GLES32.GL_CLAMP_TO_EDGE)
        GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, 0)

        val fbos = IntArray(1)
        GLES32.glGenFramebuffers(1, fbos, 0)
        rainFbo = fbos[0]

        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, rainFbo)
        GLES32.glFramebufferTexture2D(
            GLES32.GL_FRAMEBUFFER,
            GLES32.GL_COLOR_ATTACHMENT0,
            GLES32.GL_TEXTURE_2D,
            rainTexture,
            0
        )

        val status = GLES32.glCheckFramebufferStatus(GLES32.GL_FRAMEBUFFER)
        if (status != GLES32.GL_FRAMEBUFFER_COMPLETE) {
            throw RuntimeException("雨滴FBO不完整: 0x${status.toString(16)}")
        }
        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, 0)
    }

    private fun respawnDrops() {
        drops.clear()
        repeat(maxDrops) {
            drops.add(randomDrop(spawnFromTop = true))
        }
    }

    private fun randomDrop(spawnFromTop: Boolean): Drop {
        val radius = rand(radiusRangePx.first, radiusRangePx.second)
        val x = rand(0f, screenWidth.toFloat())
        val y = if (spawnFromTop) rand(screenHeight * 0.5f, screenHeight.toFloat()) else rand(0f, screenHeight.toFloat())
        val speed = rand(speedRangePx.first, speedRangePx.second)
        return Drop(x, y, radius, speed)
    }

    private fun updateDrops() {
        val now = System.nanoTime()
        val delta = ((now - lastTimeNanos) / 1_000_000_000.0f).coerceAtMost(0.05f)
        lastTimeNanos = now
        if (delta <= 0f) return

        for (i in drops.indices) {
            val drop = drops[i]
            drop.y -= drop.speed * delta
            // 轻微左右漂移，避免垂直单调
            drop.x += rand(-0.5f, 0.5f) * delta * 40f

            // 出界后重生
            if (drop.y < -drop.radius || drop.x < -drop.radius || drop.x > screenWidth + drop.radius) {
                drops[i] = randomDrop(spawnFromTop = false).copy(y = screenHeight + drop.radius)
            }
        }
    }

    private fun toNdc(x: Float, y: Float): FloatArray {
        val ndcX = x / screenWidth * 2f - 1f
        val ndcY = y / screenHeight * 2f - 1f
        return floatArrayOf(ndcX, ndcY)
    }

    private fun rand(minValue: Float, maxValue: Float): Float {
        return minValue + (maxValue - minValue) * Random.nextFloat()
    }
}
