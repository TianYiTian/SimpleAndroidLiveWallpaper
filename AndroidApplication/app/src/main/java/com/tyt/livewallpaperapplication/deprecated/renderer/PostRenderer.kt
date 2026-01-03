package com.tyt.livewallpaperapplication.deprecated.renderer

import android.opengl.GLES32
import com.tyt.livewallpaperapplication.deprecated.utils.RenderUtils
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * 通用后处理渲染器
 * 负责在 Bloom 模糊之后、最终输出之前的全屏合成
 * 支持：
 * 1. 基础场景 + Bloom 合成
 * 2. 可选雨滴折射/遮罩
 *
 * 设计目标：
 * - 与 BloomRenderer 解耦，独立管理自己的 FBO/VAO/Shader
 * - 未来可扩展更多屏幕级特效（色差/雾/颗粒等）
 */
class PostRenderer(
    private var refractionStrength: Float = 25.0f,  // 折射强度（像素偏移量，屏幕分辨率自适应）
    private var bloomIntensity: Float = 1.0f,       // Bloom 叠加强度
    private var rainHighlightStrength: Float = 0.08f // 雨滴高光增强（线性加亮）
) {

    // 输出帧缓冲与纹理（如需中间结果可启用，此处直接输出到屏幕）
    private var screenWidth: Int = 0
    private var screenHeight: Int = 0

    // 默认帧缓冲 ID（在 WallpaperService 中不是 0，需要动态查询）
    private var defaultFramebuffer: Int = 0

    // 着色器与全屏网格
    private var compositeProgram: Int = 0
    private var quadVBO: Int = 0
    private var quadVAO: Int = 0

    companion object {
        // 全屏四边形顶点（与 BloomRenderer 复用格式）
        private val QUAD_VERTICES = floatArrayOf(
            -1.0f,  1.0f,     0.0f, 1.0f,
            -1.0f, -1.0f,     0.0f, 0.0f,
             1.0f, -1.0f,     1.0f, 0.0f,
            -1.0f,  1.0f,     0.0f, 1.0f,
             1.0f, -1.0f,     1.0f, 0.0f,
             1.0f,  1.0f,     1.0f, 1.0f
        )

        private val VERTEX_SHADER = """
            #version 320 es
            in vec2 aPosition;
            in vec2 aTexCoord;
            out vec2 vTexCoord;
            void main() {
                gl_Position = vec4(aPosition, 0.0, 1.0);
                vTexCoord = aTexCoord;
            }
        """.trimIndent()

        // 片元着色器：场景 + Bloom + 可选雨滴折射/遮罩
        private val FRAGMENT_SHADER = """
            #version 320 es
            precision mediump float;

            in vec2 vTexCoord;
            out vec4 fragColor;

            uniform sampler2D uSceneColor;   // Bloom 前的颜色输出
            uniform sampler2D uBloomTex;     // 模糊后的高亮
            uniform sampler2D uRainNormal;   // RG=法线XY, B=备用, A=遮罩（0-1）
            uniform bool uHasRain;           // 是否存在雨滴纹理

            uniform float uBloomIntensity;
            uniform float uRefractionStrength;
            uniform vec2 uScreenSize;
            uniform float uRainHighlightStrength;

            void main() {
                // 将 refractionStrength 换算到纹理坐标偏移
                vec2 texel = 1.0 / uScreenSize;

                vec4 rain = uHasRain ? texture(uRainNormal, vTexCoord) : vec4(0.5, 0.5, 0.0, 0.0);
                vec2 normal = rain.xy * 2.0 - 1.0; // [0,1] -> [-1,1]
                float fresnelCaustic = rain.b;     // 菲涅尔+焦散
                float mask = rain.a;

                // 折射采样（偏移限制在若干像素）
                // 放大效果：中心偏移更大，模拟凸透镜
                float centerFactor = 1.0 - length(normal);
                vec2 offset = normal * uRefractionStrength * texel * (1.0 + centerFactor * 0.5);
                vec2 uv = clamp(vTexCoord + offset, vec2(0.0), vec2(1.0));
                vec3 scene = texture(uSceneColor, uv).rgb;

                // 原场景（无偏移，用于插值边界）
                vec3 sceneBase = texture(uSceneColor, vTexCoord).rgb;
                vec3 refracted = mix(sceneBase, scene, mask);

                // 边缘暗化（菲涅尔效应产生的深色轮廓）
                vec3 edgeColor = vec3(0.15, 0.35, 0.55);  // 深蓝色
                float edgeFactor = smoothstep(0.2, 0.7, fresnelCaustic) * mask * 0.5;
                vec3 withEdge = mix(refracted, edgeColor, edgeFactor);

                // 高光叠加（焦散产生的亮线）
                float highlight = max(0.0, fresnelCaustic - 0.5) * mask * 0.4;
                withEdge += vec3(highlight);

                // 叠加 Bloom
                vec3 bloom = texture(uBloomTex, vTexCoord).rgb;
                vec3 result = withEdge + bloom * uBloomIntensity;

                fragColor = vec4(result, 1.0);
            }
        """.trimIndent()
    }

    /**
     * 初始化后处理渲染器
     */
    fun initialize(width: Int, height: Int) {
        screenWidth = width
        screenHeight = height

        // 创建着色器
        compositeProgram = RenderUtils.createProgram(VERTEX_SHADER, FRAGMENT_SHADER)

        // 创建全屏四边形
        createQuad()
    }

    /**
     * 在 Post Pass 开始前调用，绑定默认帧缓冲并清屏
     * 这里直接输出到屏幕，如需多级后期可扩展为中间 FBO
     */
    fun beginPostPass() {
        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, defaultFramebuffer)
        GLES32.glViewport(0, 0, screenWidth, screenHeight)
        GLES32.glClear(GLES32.GL_COLOR_BUFFER_BIT)

        // 后期一般不需要深度
        GLES32.glDisable(GLES32.GL_DEPTH_TEST)
        GLES32.glDisable(GLES32.GL_BLEND)
    }

    /**
     * 结束 Post Pass，合成到屏幕
     *
     * @param sceneColor 场景颜色纹理（Bloom 前）
     * @param bloomTexture 模糊后的高亮纹理
     * @param rainNormalTexture 雨滴法线+遮罩纹理（允许为0，表示无雨滴）
     */
    fun endPostPassAndScene(
        sceneColor: Int,
        bloomTexture: Int,
        rainNormalTexture: Int
    ) {
        // 重新绑定默认帧缓冲（确保绘制到屏幕，而不是之前可能被修改的 FBO）
        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, defaultFramebuffer)

        // 确保 viewport 为全屏尺寸，避免前置 Pass（如 RainLayer）修改 viewport 的影响
        GLES32.glViewport(0, 0, screenWidth, screenHeight)

        GLES32.glUseProgram(compositeProgram)
        GLES32.glBindVertexArray(quadVAO)

        // 绑定纹理
        GLES32.glActiveTexture(GLES32.GL_TEXTURE0)
        GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, sceneColor)
        GLES32.glUniform1i(GLES32.glGetUniformLocation(compositeProgram, "uSceneColor"), 0)

        GLES32.glActiveTexture(GLES32.GL_TEXTURE1)
        GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, bloomTexture)
        GLES32.glUniform1i(GLES32.glGetUniformLocation(compositeProgram, "uBloomTex"), 1)

        GLES32.glActiveTexture(GLES32.GL_TEXTURE2)
        val hasRain = rainNormalTexture != 0
        if (hasRain) {
            GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, rainNormalTexture)
        } else {
            GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, 0)
        }
        GLES32.glUniform1i(GLES32.glGetUniformLocation(compositeProgram, "uRainNormal"), 2)

        // 参数
        GLES32.glUniform1f(GLES32.glGetUniformLocation(compositeProgram, "uBloomIntensity"), bloomIntensity)
        GLES32.glUniform1f(GLES32.glGetUniformLocation(compositeProgram, "uRefractionStrength"), refractionStrength)
        GLES32.glUniform2f(GLES32.glGetUniformLocation(compositeProgram, "uScreenSize"), screenWidth.toFloat(), screenHeight.toFloat())
        GLES32.glUniform1i(GLES32.glGetUniformLocation(compositeProgram, "uHasRain"), if (hasRain) 1 else 0)
        GLES32.glUniform1f(GLES32.glGetUniformLocation(compositeProgram, "uRainHighlightStrength"), rainHighlightStrength)

        // 绘制
        GLES32.glDrawArrays(GLES32.GL_TRIANGLES, 0, 6)

        GLES32.glBindVertexArray(0)

        // 恢复下一帧期望的状态
        GLES32.glEnable(GLES32.GL_DEPTH_TEST)
        GLES32.glDepthMask(true)
        GLES32.glEnable(GLES32.GL_BLEND)
        GLES32.glBlendFunc(GLES32.GL_ONE, GLES32.GL_ONE_MINUS_SRC_ALPHA)
    }

    /**
     * 创建全屏四边形
     */
    private fun createQuad() {
        val buffer = ByteBuffer.allocateDirect(QUAD_VERTICES.size * 4)
        buffer.order(ByteOrder.nativeOrder())
        val vertexBuffer = buffer.asFloatBuffer()
        vertexBuffer.put(QUAD_VERTICES)
        vertexBuffer.position(0)

        val vbos = IntArray(1)
        GLES32.glGenBuffers(1, vbos, 0)
        quadVBO = vbos[0]

        GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, quadVBO)
        GLES32.glBufferData(
            GLES32.GL_ARRAY_BUFFER,
            QUAD_VERTICES.size * 4,
            vertexBuffer,
            GLES32.GL_STATIC_DRAW
        )

        val vaos = IntArray(1)
        GLES32.glGenVertexArrays(1, vaos, 0)
        quadVAO = vaos[0]

        GLES32.glBindVertexArray(quadVAO)
        GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, quadVBO)

        // 位置属性
        GLES32.glEnableVertexAttribArray(0)
        GLES32.glVertexAttribPointer(0, 2, GLES32.GL_FLOAT, false, 16, 0)

        // 纹理坐标属性
        GLES32.glEnableVertexAttribArray(1)
        GLES32.glVertexAttribPointer(1, 2, GLES32.GL_FLOAT, false, 16, 8)

        GLES32.glBindVertexArray(0)
        GLES32.glBindBuffer(GLES32.GL_ARRAY_BUFFER, 0)
    }

    /**
     * 设置默认帧缓冲 ID
     * 在 WallpaperService 中，默认帧缓冲不是 0，需要在每帧开始时查询并设置
     */
    fun setDefaultFramebuffer(fbo: Int) {
        defaultFramebuffer = fbo
    }

    /**
     * 更新折射强度
     */
    fun setRefractionStrength(strength: Float) {
        refractionStrength = strength.coerceAtLeast(0.0f)
    }

    /**
     * 更新 Bloom 叠加强度
     */
    fun setBloomIntensity(intensity: Float) {
        bloomIntensity = intensity.coerceAtLeast(0.0f)
    }

    /**
     * 设置雨滴高光强度
     */
    fun setRainHighlightStrength(strength: Float) {
        rainHighlightStrength = strength.coerceAtLeast(0.0f)
    }

    /**
     * 释放资源
     */
    fun release() {
        if (compositeProgram != 0) GLES32.glDeleteProgram(compositeProgram)
        if (quadVBO != 0) GLES32.glDeleteBuffers(1, intArrayOf(quadVBO), 0)
        if (quadVAO != 0) GLES32.glDeleteVertexArrays(1, intArrayOf(quadVAO), 0)
    }
}
