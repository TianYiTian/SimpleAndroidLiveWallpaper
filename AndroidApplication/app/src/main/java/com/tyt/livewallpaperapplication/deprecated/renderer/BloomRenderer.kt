package com.tyt.livewallpaperapplication.deprecated.renderer

import android.opengl.GLES32
import android.util.Log
import com.tyt.livewallpaperapplication.deprecated.layer.BloomCircleLayer
import com.tyt.livewallpaperapplication.deprecated.utils.RenderUtils
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * 辉光（Bloom）后期处理渲染器（OpenGL ES 3.2 特性）
 *
 * 使用 Multiple Render Targets (MRT) 实现高质量辉光效果
 *
 * 渲染流程：
 * 1. 第一遍：渲染场景到 FBO，分离颜色和高亮区域（使用 MRT）
 * 2. 第二遍：对高亮区域进行高斯模糊（多次迭代）
 * 3. 第三遍：合成原始颜色 + 模糊的高亮到屏幕
 *
 * @param brightThreshold 高亮提取阈值 (0.0-1.0)，默认0.6
 * @param blurIterations 模糊迭代次数 (1-10)，默认2次
 *                       - 2次: 半径~10px（默认，轻微光晕）
 *                       - 4次: 半径~40px（推荐，明显光晕）
 *                       - 6次: 半径~100px（强烈光晕，高端设备）
 */
class BloomRenderer(
    private var brightThreshold: Float = 0.6f,  // 默认值与原硬编码一致，保持向后兼容
    private val blurIterations: Int = 2  // 模糊迭代次数，默认2次（向后兼容）
) {

    // 辉光叠加强度（仅在 composite 路径使用；PostRenderer 管线会在外部处理）
    private var bloomIntensity: Float = 0.8f

    // ==================== FBO 和纹理 ====================
    private var colorFBO: Int = 0             // 颜色 FBO（Pass 1：预乘Alpha混合）
    private var colorTexture: Int = 0         // 颜色纹理
    private var brightnessFBO: Int = 0        // 亮度 FBO（Pass 2：加法混合）
    private var brightnessTexture: Int = 0    // 高亮纹理
    private var blurFBO1: Int = 0             // 模糊 FBO 1
    private var blurTexture1: Int = 0         // 模糊纹理 1
    private var blurFBO2: Int = 0             // 模糊 FBO 2
    private var blurTexture2: Int = 0         // 模糊纹理 2

    // 深度渲染缓冲区（共享深度信息）
    private var depthRBO: Int = 0             // 深度渲染缓冲区

    private var screenWidth: Int = 0
    private var screenHeight: Int = 0

    // ==================== 着色器程序 ====================
    private var blurProgram: Int = 0          // 高斯模糊着色器
    private var compositeProgram: Int = 0     // 合成着色器

    // ==================== 全屏四边形 ====================
    private var quadVBO: Int = 0
    private var quadVAO: Int = 0

    companion object {
        // 全屏四边形顶点
        private val QUAD_VERTICES = floatArrayOf(
            // 位置 (x, y)    // 纹理坐标 (u, v)
            -1.0f,  1.0f,     0.0f, 1.0f,
            -1.0f, -1.0f,     0.0f, 0.0f,
             1.0f, -1.0f,     1.0f, 0.0f,
            -1.0f,  1.0f,     0.0f, 1.0f,
             1.0f, -1.0f,     1.0f, 0.0f,
             1.0f,  1.0f,     1.0f, 1.0f
        )

        // 高斯模糊着色器（两次 pass：水平和垂直）
        private val BLUR_VERTEX_SHADER = """
            #version 320 es

            in vec2 aPosition;
            in vec2 aTexCoord;

            out vec2 vTexCoord;

            void main() {
                gl_Position = vec4(aPosition, 0.0, 1.0);
                vTexCoord = aTexCoord;
            }
        """.trimIndent()

        private val BLUR_FRAGMENT_SHADER = """
            #version 320 es
            precision mediump float;

            in vec2 vTexCoord;
            out vec4 fragColor;

            uniform sampler2D uTexture;
            uniform vec2 uDirection;  // (1, 0) 水平 或 (0, 1) 垂直

            // 5 tap 高斯核
            const float weights[5] = float[](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);

            void main() {
                vec2 texelSize = 1.0 / vec2(textureSize(uTexture, 0));
                vec3 result = texture(uTexture, vTexCoord).rgb * weights[0];

                for (int i = 1; i < 5; i++) {
                    vec2 offset = uDirection * float(i) * texelSize;
                    result += texture(uTexture, vTexCoord + offset).rgb * weights[i];
                    result += texture(uTexture, vTexCoord - offset).rgb * weights[i];
                }

                fragColor = vec4(result, 1.0);
            }
        """.trimIndent()

        // 合成着色器（叠加辉光）
        private val COMPOSITE_VERTEX_SHADER = BLUR_VERTEX_SHADER

        private val COMPOSITE_FRAGMENT_SHADER = """
            #version 320 es
            precision mediump float;

            in vec2 vTexCoord;
            out vec4 fragColor;

            uniform sampler2D uColorTexture;
            uniform sampler2D uBloomTexture;
            uniform float uBloomIntensity;

            void main() {
                vec3 color = texture(uColorTexture, vTexCoord).rgb;
                vec3 bloom = texture(uBloomTexture, vTexCoord).rgb;

                // 叠加辉光（可调强度）
                vec3 result = color + bloom * uBloomIntensity;

                // Tone Mapping 已禁用，保留辉光的完整强度
                // 如需防止过曝，可使用更温和的曲线：result = pow(result, vec3(0.9))

                fragColor = vec4(result, 1.0);
            }
        """.trimIndent()
    }

    /**
     * 初始化辉光渲染器
     */
    fun initialize(width: Int, height: Int) {
        screenWidth = width
        screenHeight = height

        // 创建纹理
        createTextures()

        // 创建 FBO
        createFramebuffers()

        // 创建着色器程序
        blurProgram = RenderUtils.createProgram(BLUR_VERTEX_SHADER, BLUR_FRAGMENT_SHADER)
        compositeProgram = RenderUtils.createProgram(COMPOSITE_VERTEX_SHADER, COMPOSITE_FRAGMENT_SHADER)

        // 创建全屏四边形
        createQuad()

        Log.i("BloomRenderer", "初始化完成：${screenWidth}x${screenHeight}")
    }

    /**
     * 创建纹理
     *
     * 使用HDR纹理格式以支持 >1.0 的辉光亮度值：
     * - colorTexture: 8位（存储正常场景颜色 [0,1]）
     * - brightnessTexture, blurTexture1, blurTexture2: 16位浮点HDR纹理（支持高亮度辉光）
     */
    private fun createTextures() {
        val textures = IntArray(4)
        GLES32.glGenTextures(4, textures, 0)
        colorTexture = textures[0]
        brightnessTexture = textures[1]
        blurTexture1 = textures[2]
        blurTexture2 = textures[3]

        // 为不同纹理配置不同的格式
        for (i in textures.indices) {
            val texture = textures[i]
            GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, texture)

            if (texture == colorTexture) {
                // colorTexture: 8位即可（存储正常颜色范围 [0,1]）
                GLES32.glTexImage2D(
                    GLES32.GL_TEXTURE_2D, 0, GLES32.GL_RGBA,
                    screenWidth, screenHeight, 0,
                    GLES32.GL_RGBA, GLES32.GL_UNSIGNED_BYTE, null
                )
            } else {
                // brightnessTexture, blurTexture1, blurTexture2: 使用16位浮点HDR纹理
                // 支持存储 >1.0 的辉光亮度值，避免截断
                GLES32.glTexImage2D(
                    GLES32.GL_TEXTURE_2D, 0, GLES32.GL_RGBA16F,  // 16位浮点内部格式
                    screenWidth, screenHeight, 0,
                    GLES32.GL_RGBA, GLES32.GL_HALF_FLOAT, null   // 半精度浮点数据
                )
            }

            GLES32.glTexParameteri(GLES32.GL_TEXTURE_2D, GLES32.GL_TEXTURE_MIN_FILTER, GLES32.GL_LINEAR)
            GLES32.glTexParameteri(GLES32.GL_TEXTURE_2D, GLES32.GL_TEXTURE_MAG_FILTER, GLES32.GL_LINEAR)
            GLES32.glTexParameteri(GLES32.GL_TEXTURE_2D, GLES32.GL_TEXTURE_WRAP_S, GLES32.GL_CLAMP_TO_EDGE)
            GLES32.glTexParameteri(GLES32.GL_TEXTURE_2D, GLES32.GL_TEXTURE_WRAP_T, GLES32.GL_CLAMP_TO_EDGE)
        }

        GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, 0)
    }

    /**
     * 创建帧缓冲对象（双Pass架构）
     * Pass 1: colorFBO（预乘Alpha混合 + 深度测试）
     * Pass 2: brightnessFBO（加法混合 + 无深度测试）
     */
    private fun createFramebuffers() {
        // 创建深度渲染缓冲区（colorFBO和brightnessFBO共享）
        val rbos = IntArray(1)
        GLES32.glGenRenderbuffers(1, rbos, 0)
        depthRBO = rbos[0]

        GLES32.glBindRenderbuffer(GLES32.GL_RENDERBUFFER, depthRBO)
        GLES32.glRenderbufferStorage(
            GLES32.GL_RENDERBUFFER,
            GLES32.GL_DEPTH_COMPONENT24,
            screenWidth,
            screenHeight
        )
        GLES32.glBindRenderbuffer(GLES32.GL_RENDERBUFFER, 0)

        // 创建 FBO
        val fbos = IntArray(4)
        GLES32.glGenFramebuffers(4, fbos, 0)
        colorFBO = fbos[0]
        brightnessFBO = fbos[1]
        blurFBO1 = fbos[2]
        blurFBO2 = fbos[3]

        // 配置 colorFBO（Pass 1：颜色输出）
        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, colorFBO)
        GLES32.glFramebufferTexture2D(
            GLES32.GL_FRAMEBUFFER,
            GLES32.GL_COLOR_ATTACHMENT0,
            GLES32.GL_TEXTURE_2D,
            colorTexture,
            0
        )
        // 附加深度缓冲区
        GLES32.glFramebufferRenderbuffer(
            GLES32.GL_FRAMEBUFFER,
            GLES32.GL_DEPTH_ATTACHMENT,
            GLES32.GL_RENDERBUFFER,
            depthRBO
        )
        checkFramebufferStatus("颜色 FBO")

        // 配置 brightnessFBO（Pass 2：亮度输出）
        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, brightnessFBO)
        GLES32.glFramebufferTexture2D(
            GLES32.GL_FRAMEBUFFER,
            GLES32.GL_COLOR_ATTACHMENT0,
            GLES32.GL_TEXTURE_2D,
            brightnessTexture,
            0
        )
        // 附加深度缓冲区（复用 colorPass 的深度信息，实现辉光的深度遮挡）
        GLES32.glFramebufferRenderbuffer(
            GLES32.GL_FRAMEBUFFER,
            GLES32.GL_DEPTH_ATTACHMENT,
            GLES32.GL_RENDERBUFFER,
            depthRBO
        )
        checkFramebufferStatus("亮度 FBO")

        // 配置模糊 FBO 1
        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, blurFBO1)
        GLES32.glFramebufferTexture2D(
            GLES32.GL_FRAMEBUFFER,
            GLES32.GL_COLOR_ATTACHMENT0,
            GLES32.GL_TEXTURE_2D,
            blurTexture1,
            0
        )
        checkFramebufferStatus("模糊 FBO 1")

        // 配置模糊 FBO 2
        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, blurFBO2)
        GLES32.glFramebufferTexture2D(
            GLES32.GL_FRAMEBUFFER,
            GLES32.GL_COLOR_ATTACHMENT0,
            GLES32.GL_TEXTURE_2D,
            blurTexture2,
            0
        )
        checkFramebufferStatus("模糊 FBO 2")

        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, 0)
    }

    /**
     * 检查 FBO 完整性
     */
    private fun checkFramebufferStatus(name: String) {
        val status = GLES32.glCheckFramebufferStatus(GLES32.GL_FRAMEBUFFER)
        if (status != GLES32.GL_FRAMEBUFFER_COMPLETE) {
            throw RuntimeException("$name 不完整: 0x${status.toString(16)}")
        }
    }

    /**
     * 创建全屏四边形
     */
    private fun createQuad() {
        // 创建 VBO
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

        // 创建 VAO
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
     * 开始颜色Pass（第一遍）
     * 配置：预乘Alpha混合 + 深度测试启用
     */
    fun beginColorPass() {
        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, colorFBO)
        GLES32.glViewport(0, 0, screenWidth, screenHeight)
        GLES32.glClear(GLES32.GL_COLOR_BUFFER_BIT or GLES32.GL_DEPTH_BUFFER_BIT)

        // 预乘Alpha混合（正常叠加）
        GLES32.glEnable(GLES32.GL_BLEND)
        GLES32.glBlendFunc(GLES32.GL_ONE, GLES32.GL_ONE_MINUS_SRC_ALPHA)

        // 启用深度测试（正确处理前后关系）
        GLES32.glEnable(GLES32.GL_DEPTH_TEST)
        GLES32.glDepthFunc(GLES32.GL_LESS)  // 显式重置深度函数，防止 brightnessPass 的 GL_LEQUAL 状态残留
        GLES32.glDepthMask(true)
    }

    /**
     * 开始亮度Pass（第二遍）
     * 配置：加法混合 + 深度测试启用（只读）
     */
    fun beginBrightnessPass() {
        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, brightnessFBO)
        GLES32.glViewport(0, 0, screenWidth, screenHeight)

        // 清空亮度纹理（注意：不清除深度缓冲，保留 colorPass 的深度信息）
        GLES32.glClear(GLES32.GL_COLOR_BUFFER_BIT)

        // 加法混合（辉光累积）
        GLES32.glEnable(GLES32.GL_BLEND)
        GLES32.glBlendFunc(GLES32.GL_ONE, GLES32.GL_ONE)

        // 启用深度测试（读取 colorPass 的深度信息，实现辉光遮挡）
        GLES32.glEnable(GLES32.GL_DEPTH_TEST)
        GLES32.glDepthFunc(GLES32.GL_LEQUAL)  // 深度小于等于通过（与 colorPass 一致）
        GLES32.glDepthMask(false)  // 禁止写入深度（只读取，不修改）

        // 设置全局亮度阈值（应用到所有 BloomCircleLayer）
        BloomCircleLayer.setGlobalBrightThreshold(brightThreshold)
    }

    /**
     * 结束场景渲染并应用辉光效果
     * 在绘制场景后调用
     */
    fun endSceneAndApplyBloom() {
        // 第二遍：模糊高亮纹理
        blurBrightness()

        // 第三遍：合成到屏幕
        composite()
    }

    /**
     * 结束场景渲染，仅执行模糊，不直接合成到屏幕
     * 适用于自定义后期管线（例如折射/色差等在外部合成）
     */
    fun endSceneAndBlurOnly() {
        blurBrightness()
    }

    /**
     * 第二遍：模糊高亮纹理
     */
    private fun blurBrightness() {
        GLES32.glUseProgram(blurProgram)
        GLES32.glBindVertexArray(quadVAO)
        GLES32.glDisable(GLES32.GL_DEPTH_TEST)
        GLES32.glDisable(GLES32.GL_BLEND)

        val textureHandle = GLES32.glGetUniformLocation(blurProgram, "uTexture")
        val directionHandle = GLES32.glGetUniformLocation(blurProgram, "uDirection")

        // 第一次迭代的输入纹理是 brightnessTexture
        var currentInputTexture = brightnessTexture

        // 多次迭代模糊以增强辉光扩散效果
        for (i in 0 until blurIterations) {
            // Pass 1: 水平模糊
            GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, blurFBO1)
            GLES32.glActiveTexture(GLES32.GL_TEXTURE0)
            GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, currentInputTexture)
            GLES32.glUniform1i(textureHandle, 0)
            GLES32.glUniform2f(directionHandle, 1.0f, 0.0f)  // 水平
            GLES32.glDrawArrays(GLES32.GL_TRIANGLES, 0, 6)

            // Pass 2: 垂直模糊
            GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, blurFBO2)
            GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, blurTexture1)
            GLES32.glUniform2f(directionHandle, 0.0f, 1.0f)  // 垂直
            GLES32.glDrawArrays(GLES32.GL_TRIANGLES, 0, 6)

            // 下一次迭代的输入是上一次的输出
            currentInputTexture = blurTexture2
        }

        GLES32.glBindVertexArray(0)
    }

    /**
     * 第三遍：合成到屏幕
     */
    private fun composite() {
        GLES32.glBindFramebuffer(GLES32.GL_FRAMEBUFFER, 0)
        GLES32.glViewport(0, 0, screenWidth, screenHeight)
        GLES32.glClear(GLES32.GL_COLOR_BUFFER_BIT)

        GLES32.glUseProgram(compositeProgram)
        GLES32.glBindVertexArray(quadVAO)

        // 绑定纹理
        GLES32.glActiveTexture(GLES32.GL_TEXTURE0)
        GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, colorTexture)
        GLES32.glUniform1i(GLES32.glGetUniformLocation(compositeProgram, "uColorTexture"), 0)

        GLES32.glActiveTexture(GLES32.GL_TEXTURE1)
        GLES32.glBindTexture(GLES32.GL_TEXTURE_2D, blurTexture2)
        GLES32.glUniform1i(GLES32.glGetUniformLocation(compositeProgram, "uBloomTexture"), 1)

        GLES32.glUniform1f(GLES32.glGetUniformLocation(compositeProgram, "uBloomIntensity"), bloomIntensity)

        // 绘制全屏四边形
        GLES32.glDrawArrays(GLES32.GL_TRIANGLES, 0, 6)

        GLES32.glBindVertexArray(0)

        // 恢复 CircleRenderer 期望的状态（用于下一帧）
        GLES32.glEnable(GLES32.GL_DEPTH_TEST)
        GLES32.glDepthMask(true)
        GLES32.glEnable(GLES32.GL_BLEND)
        GLES32.glBlendFunc(GLES32.GL_ONE, GLES32.GL_ONE_MINUS_SRC_ALPHA)
    }

    /**
     * 设置辉光强度
     */
    fun setBloomIntensity(intensity: Float) {
        bloomIntensity = intensity.coerceIn(0.0f, 2.0f)
    }

    /**
     * 设置亮度阈值
     */
    fun setBrightThreshold(threshold: Float) {
        brightThreshold = threshold.coerceIn(0.0f, 1.0f)
    }

    /**
     * 获取颜色纹理（Color Pass 输出）
     */
    fun getColorTexture(): Int = colorTexture

    /**
     * 获取模糊后的高亮纹理（Bloom 输出）
     */
    fun getBloomTexture(): Int = blurTexture2

    /**
     * 释放资源
     */
    fun release() {
        if (colorFBO != 0) GLES32.glDeleteFramebuffers(4, intArrayOf(colorFBO, brightnessFBO, blurFBO1, blurFBO2), 0)
        if (depthRBO != 0) GLES32.glDeleteRenderbuffers(1, intArrayOf(depthRBO), 0)
        if (colorTexture != 0) GLES32.glDeleteTextures(4, intArrayOf(colorTexture, brightnessTexture, blurTexture1, blurTexture2), 0)
        if (blurProgram != 0) GLES32.glDeleteProgram(blurProgram)
        if (compositeProgram != 0) GLES32.glDeleteProgram(compositeProgram)
        if (quadVBO != 0) GLES32.glDeleteBuffers(1, intArrayOf(quadVBO), 0)
        if (quadVAO != 0) GLES32.glDeleteVertexArrays(1, intArrayOf(quadVAO), 0)
    }
}
