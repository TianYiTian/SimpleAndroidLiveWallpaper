package com.tyt.livewallpaperapplication.deprecated.utils

import android.app.ActivityManager
import android.content.Context
import android.opengl.EGL14
import android.opengl.EGLExt
import android.opengl.GLES32
import android.opengl.Matrix
import android.util.Log

/**
 * OpenGL 渲染工具类
 * 提供通用的矩阵计算、着色器编译等工具方法
 */
object RenderUtils {

    /**
     * 创建平移矩阵（列主序）
     *
     * 使用Android的Matrix工具类创建3D平移变换
     *
     * @param tx X轴平移量
     * @param ty Y轴平移量
     * @param tz Z轴平移量（深度）
     * @return 4x4平移矩阵
     */
    fun createTranslationMatrix(tx: Float, ty: Float, tz: Float): FloatArray {
        val matrix = FloatArray(16)
        Matrix.setIdentityM(matrix, 0)
        Matrix.translateM(matrix, 0, tx, ty, tz)
        return matrix
    }

    /**
     * 创建透视投影矩阵
     *
     * 使用45度视场角的透视投影，模拟真实的3D深度效果
     *
     * @param aspectRatio 屏幕宽高比（width / height）
     * @return 4x4透视投影矩阵
     */
    fun createPerspectiveMatrix(aspectRatio: Float): FloatArray {
        val matrix = FloatArray(16)
        Matrix.perspectiveM(
            matrix,
            0,              // offset
            45f,            // fovy（视场角45度）
            aspectRatio,    // aspect（宽高比）
            0.1f,             // near（近裁剪面）
            10f             // far（远裁剪面）
        )
        return matrix
    }

    /**
     * 创建正交投影矩阵
     *
     * 正交投影不会因深度变化而缩放物体，适合需要旋转但不希望透视变形的场景。
     * 使用与透视投影相同的视口范围，确保切换时图层大小一致。
     *
     * @param aspectRatio 屏幕宽高比（width / height）
     * @return 4x4正交投影矩阵
     */
    fun createOrthographicMatrix(aspectRatio: Float): FloatArray {
        val matrix = FloatArray(16)
        // 正交投影范围与透视投影在 z=baseZ 时的视野一致
        // 对于透视投影 FOV=45°，在 z=-1 处的视野高度为 2*tan(22.5°) ≈ 0.828
        // 这里直接使用 [-aspectRatio, aspectRatio] × [-1, 1] 的标准范围
        Matrix.orthoM(
            matrix,
            0,
            -aspectRatio,   // left
            aspectRatio,    // right
            -1f,            // bottom
            1f,             // top
            0.1f,           // near
            20f             // far（增大以容纳旋转后的深度变化）
        )
        return matrix
    }

    /**
     * 加载并编译着色器
     *
     * @param type 着色器类型(GLES32.GL_VERTEX_SHADER 或 GLES32.GL_FRAGMENT_SHADER)
     * @param shaderCode 着色器源代码
     * @return 编译后的着色器句柄
     * @throws RuntimeException 如果编译失败
     */
    fun loadShader(type: Int, shaderCode: String): Int {
        val shader = GLES32.glCreateShader(type)
        GLES32.glShaderSource(shader, shaderCode)
        GLES32.glCompileShader(shader)

        // 检查编译状态
        val compiled = IntArray(1)
        GLES32.glGetShaderiv(shader, GLES32.GL_COMPILE_STATUS, compiled, 0)
        if (compiled[0] == 0) {
            val error = GLES32.glGetShaderInfoLog(shader)
            GLES32.glDeleteShader(shader)
            throw RuntimeException("编译着色器失败: $error")
        }

        return shader
    }

    /**
     * 创建并链接着色器程序
     *
     * @param vertexShaderCode 顶点着色器源代码
     * @param fragmentShaderCode 片段着色器源代码
     * @return 链接后的着色器程序句柄
     * @throws RuntimeException 如果链接失败
     */
    fun createProgram(vertexShaderCode: String, fragmentShaderCode: String): Int {
        val vertexShader = loadShader(GLES32.GL_VERTEX_SHADER, vertexShaderCode)
        val fragmentShader = loadShader(GLES32.GL_FRAGMENT_SHADER, fragmentShaderCode)

        val program = GLES32.glCreateProgram()
        GLES32.glAttachShader(program, vertexShader)
        GLES32.glAttachShader(program, fragmentShader)
        GLES32.glLinkProgram(program)

        // 检查链接状态
        val linkStatus = IntArray(1)
        GLES32.glGetProgramiv(program, GLES32.GL_LINK_STATUS, linkStatus, 0)
        if (linkStatus[0] != GLES32.GL_TRUE) {
            val error = GLES32.glGetProgramInfoLog(program)
            GLES32.glDeleteProgram(program)
            throw RuntimeException("链接着色器程序失败: $error")
        }

        // 着色器已链接到程序，可以删除
        GLES32.glDeleteShader(vertexShader)
        GLES32.glDeleteShader(fragmentShader)

        return program
    }

    /**
     * 计算透视投影的深度补偿因子
     * 用于使物体在不同深度保持相同的屏幕大小
     *
     * 透视投影中，物体离相机越远（Z值越负），显示越小。
     * 此函数计算一个缩放因子，用于补偿这种透视缩放效果。
     *
     * 数学原理：
     * - 透视投影的缩放公式：screen_size = world_size * f / |Z|
     * - 要保持 screen_size 恒定，需要：world_size = |Z| / f
     * - 因此补偿因子为：compensation = |Z| / f
     *
     * @param baseZ Z轴深度位置（负值表示离相机的距离）
     * @return 深度补偿因子（用于缩放顶点坐标）
     * @deprecated 使用 calculateDepthCompensationX 和 calculateDepthCompensationY 以正确处理 X/Y 轴的不同缩放
     */
    @Deprecated("使用 calculateDepthCompensationX 和 calculateDepthCompensationY 以正确处理 X/Y 轴的不同缩放")
    fun calculateDepthCompensation(baseZ: Float): Float {
        val fov = 45f  // 视场角（与 createPerspectiveMatrix 保持一致）
        val f = 1.0f / Math.tan(Math.toRadians(fov.toDouble() / 2.0)).toFloat()
        return Math.abs(baseZ) / f
    }

    /**
     * 计算透视投影的 X 轴深度补偿因子
     * 用于使物体在不同深度保持相同的屏幕大小，考虑了宽高比的影响
     *
     * 在透视投影中，X 轴的缩放受到视场角和宽高比的共同影响。
     * 此函数计算 X 轴专用的补偿因子。
     *
     * 数学原理：
     * - X 轴透视投影缩放：x_screen = x_world * (f / aspectRatio) / |Z|
     * - 要保持 x_screen 恒定，需要：x_world = |Z| * aspectRatio / f
     * - 因此 X 轴补偿因子为：compensation_x = |Z| / f * aspectRatio
     *
     * @param baseZ Z轴深度位置（负值表示离相机的距离）
     * @param aspectRatio 屏幕宽高比（width / height）
     * @return X 轴深度补偿因子
     */
    fun calculateDepthCompensationX(baseZ: Float, aspectRatio: Float): Float {
        val fov = 45f  // 视场角（与 createPerspectiveMatrix 保持一致）
        val f = 1.0f / Math.tan(Math.toRadians(fov.toDouble() / 2.0)).toFloat()
        return Math.abs(baseZ) / f * aspectRatio
    }

    /**
     * 计算透视投影的 Y 轴深度补偿因子
     * 用于使物体在不同深度保持相同的屏幕大小
     *
     * 在透视投影中，Y 轴的缩放只受视场角的影响。
     * 此函数计算 Y 轴专用的补偿因子。
     *
     * 数学原理：
     * - Y 轴透视投影缩放：y_screen = y_world * f / |Z|
     * - 要保持 y_screen 恒定，需要：y_world = |Z| / f
     * - 因此 Y 轴补偿因子为：compensation_y = |Z| / f
     *
     * @param baseZ Z轴深度位置（负值表示离相机的距离）
     * @return Y 轴深度补偿因子
     */
    fun calculateDepthCompensationY(baseZ: Float): Float {
        val fov = 45f  // 视场角（与 createPerspectiveMatrix 保持一致）
        val f = 1.0f / Math.tan(Math.toRadians(fov.toDouble() / 2.0)).toFloat()
        return Math.abs(baseZ) / f
    }

    /**
     * 计算圆形在世界空间的半径，考虑透视投影的影响
     *
     * 透视投影会根据视场角（FOV）和宽高比对世界坐标进行缩放。
     * 本函数计算在投影后不会被裁剪的最大圆形半径。
     *
     * @param depth 保留参数（用于未来可能的深度相关效果）
     * @param aspectRatio 屏幕宽高比（width / height）
     * @param radiusScale 相对于最大圆的缩放比例（0.0-1.0）
     * @return 圆形半径（世界空间）
     */
    fun calculateCircleRadius(depth: Float, aspectRatio: Float, radiusScale: Float): Float {
        // 计算透视投影的缩放因子（与 createPerspectiveMatrix 中的 FOV 保持一致）
        val fov = 45f  // 视场角（度）
        val f = 1.0f / Math.tan(Math.toRadians(fov.toDouble() / 2.0)).toFloat()

        // 计算 Y 和 X 方向的最大半径（世界空间）
        // Y 方向：Y_screen = Y_world * f，要求 Y_screen <= 1.0
        val maxYRadius = 1.0f / f

        // X 方向：X_screen = X_world * (f / aspectRatio)，要求 X_screen <= 1.0
        val maxXRadius = aspectRatio / f

        // 取较小值，确保圆形在两个方向都不被裁剪（最大内切圆）
        val maxRadius = Math.min(maxYRadius, maxXRadius)

        // 保留 20% 缓冲空间，允许辉光（1.5倍扩展）适度超出边界
        // 这样圆形本身完整可见，辉光边缘可能被轻微裁剪
        val bufferFactor = 1.5f
        val maxCircleRadius = maxRadius / bufferFactor

        return maxCircleRadius * radiusScale
    }

    /**
     * 检测设备支持的 OpenGL ES 版本
     *
     * @param context Android 上下文
     * @return 支持的版本代码（20=ES2.0, 30=ES3.0, 31=ES3.1, 32=ES3.2）
     */
    fun getSupportedGLVersion(context: Context): Int {
        val activityManager = context.getSystemService(Context.ACTIVITY_SERVICE) as ActivityManager
        val configInfo = activityManager.deviceConfigurationInfo
        return when {
            configInfo.reqGlEsVersion >= 0x00030002 -> 32 // OpenGL ES 3.2
            configInfo.reqGlEsVersion >= 0x00030001 -> 31 // OpenGL ES 3.1
            configInfo.reqGlEsVersion >= 0x00030000 -> 30 // OpenGL ES 3.0
            else -> 20 // OpenGL ES 2.0
        }
    }

    /**
     * 创建带版本检测的 EGL 上下文属性（已废弃，使用 EGL15 版本）
     *
     * 如果设备不支持期望的版本，自动降级到 OpenGL ES 2.0
     *
     * @param preferredVersion 期望的版本（3 表示 OpenGL ES 3.x）
     * @param supportedVersion 设备支持的版本代码
     * @return EGL 上下文属性数组
     * @deprecated 使用 createContextAttributesForEGL15 以获得更精确的版本控制
     */
    @Deprecated("使用 createContextAttributesForEGL15 以获得更精确的版本控制")
    fun createContextAttributes(preferredVersion: Int, supportedVersion: Int): IntArray {
        val version = if (supportedVersion >= preferredVersion * 10) preferredVersion else 2
        Log.i("RenderUtils", "创建 OpenGL ES $version.0 上下文（设备支持版本: $supportedVersion）")
        return intArrayOf(
            0x3098, version, // EGL_CONTEXT_CLIENT_VERSION
            EGL14.EGL_NONE
        )
    }

    /**
     * 创建适用于 EGL15 的上下文属性（支持精确版本控制）
     *
     * EGL15 允许分别指定主版本号和子版本号，实现精确的 OpenGL ES 版本控制。
     * 如果设备不支持期望的版本，会自动降级到支持的最高版本。
     *
     * @param majorVersion 期望的主版本号（如 3）
     * @param minorVersion 期望的子版本号（如 2）
     * @param supportedVersion 设备支持的版本代码（来自 getSupportedGLVersion）
     * @return EGL15 上下文属性数组
     */
    fun createContextAttributesForEGL15(
        majorVersion: Int,
        minorVersion: Int,
        supportedVersion: Int
    ): IntArray {
        val requestedVersion = majorVersion * 10 + minorVersion

        return if (supportedVersion >= requestedVersion) {
            Log.i(
                "RenderUtils",
                "创建 OpenGL ES $majorVersion.$minorVersion 上下文（设备支持版本: $supportedVersion）"
            )
            intArrayOf(
                EGLExt.EGL_CONTEXT_MAJOR_VERSION_KHR, majorVersion,
                EGLExt.EGL_CONTEXT_MINOR_VERSION_KHR, minorVersion,
                EGL14.EGL_NONE
            )
        } else if (supportedVersion >= 30) {
            Log.w(
                "RenderUtils",
                "设备不支持 ES $majorVersion.$minorVersion，降级到 3.0（设备支持: $supportedVersion）"
            )
            intArrayOf(
                EGLExt.EGL_CONTEXT_MAJOR_VERSION_KHR, 3,
                EGLExt.EGL_CONTEXT_MINOR_VERSION_KHR, 0,
                EGL14.EGL_NONE
            )
        } else {
            Log.w(
                "RenderUtils",
                "设备不支持 ES 3.x，降级到 2.0（设备支持: $supportedVersion）"
            )
            intArrayOf(
                EGLExt.EGL_CONTEXT_MAJOR_VERSION_KHR, 2,
                EGLExt.EGL_CONTEXT_MINOR_VERSION_KHR, 0,
                EGL14.EGL_NONE
            )
        }
    }

    /**
     * 检查 OpenGL 错误（调试用）
     *
     * 在开发阶段每个关键 GL 调用后使用，帮助定位问题
     *
     * @param tag 错误标识，用于日志输出
     */
    fun checkGLError(tag: String) {
        var error: Int
        while (GLES32.glGetError().also { error = it } != GLES32.GL_NO_ERROR) {
            Log.e("OpenGL", "GL 错误 at $tag: 0x${error.toString(16)}")
        }
    }

    /**
     * 创建计算着色器程序（OpenGL ES 3.2 特性）
     *
     * @param computeShaderCode 计算着色器源代码
     * @return 链接后的计算着色器程序句柄
     * @throws RuntimeException 如果编译或链接失败
     */
    fun createComputeProgram(computeShaderCode: String): Int {
        val computeShader = loadShader(GLES32.GL_COMPUTE_SHADER, computeShaderCode)

        val program = GLES32.glCreateProgram()
        GLES32.glAttachShader(program, computeShader)
        GLES32.glLinkProgram(program)

        // 检查链接状态
        val linkStatus = IntArray(1)
        GLES32.glGetProgramiv(program, GLES32.GL_LINK_STATUS, linkStatus, 0)
        if (linkStatus[0] != GLES32.GL_TRUE) {
            val error = GLES32.glGetProgramInfoLog(program)
            GLES32.glDeleteProgram(program)
            throw RuntimeException("链接计算着色器程序失败: $error")
        }

        // 着色器已链接到程序，可以删除
        GLES32.glDeleteShader(computeShader)

        return program
    }

    // ==================== 重力感应旋转相关方法 ====================

    /**
     * 从重力向量计算旋转轴(垂直于重力方向)
     *
     * 旋转轴在XY平面内,垂直于重力向量的XY分量。
     * 这样可以实现"设备倾斜时图层跟随晃动"的效果。
     *
     * 数学原理:
     * - 重力向量 [gx, gy] 在XY平面的垂直向量是 [-gy, gx]
     * - 归一化后得到单位旋转轴
     *
     * 边界情况:
     * - 设备平放时(XY重力分量接近0),返回默认Z轴 [0, 0, 1]
     *
     * @param gravity 重力向量 [x, y, z],单位 m/s²,范围约 [-9.8, 9.8]
     * @return 旋转轴单位向量 [axisX, axisY, axisZ]
     */
    fun calculateRotationAxis(gravity: FloatArray): FloatArray {
        val gx = gravity[0]
        val gy = gravity[1]

        // 计算XY平面重力的模长
        val length = Math.sqrt((gx * gx + gy * gy).toDouble()).toFloat()

        // 边界情况: 设备平放时(XY重力分量过小),返回默认Z轴
        if (length < 0.01f) {
            return floatArrayOf(0f, 0f, 1f)
        }

        // 计算垂直向量并归一化
        // 垂直向量: (gx, gy) -> (-gy, gx)
        val axisX = -gy / length
        val axisY = gx / length
        val axisZ = 0f  // 旋转轴在XY平面内

        return floatArrayOf(axisX, axisY, axisZ)
    }

    /**
     * 从重力向量计算旋转角度
     *
     * 根据设备倾斜程度(XY平面重力的模长)计算图层应该旋转的角度。
     * 倾斜越大,旋转角度越大。
     *
     * 映射规则:
     * - 设备完全横放(XY重力 = 9.8 m/s²) → 最大旋转角度 30°
     * - 设备平放(XY重力 = 0 m/s²) → 旋转角度 0°
     *
     * @param gravity 重力向量 [x, y, z],单位 m/s²
     * @param rotationFactor 旋转响应系数 (0.0=不旋转, 1.0=标准旋转, 2.0=夸张旋转)
     * @return 旋转角度(度数),范围 [-45°, 45°]
     */
    fun calculateRotationAngle(gravity: FloatArray, rotationFactor: Float): Float {
        val gx = gravity[0]
        val gy = gravity[1]

        // 检查数据有效性
        if (gx.isNaN() || gy.isNaN() || gx.isInfinite() || gy.isInfinite()) {
            return 0f  // 数据异常时不旋转
        }

        // 计算XY平面重力的模长(表示倾斜程度)
        val tiltMagnitude = Math.sqrt((gx * gx + gy * gy).toDouble()).toFloat()

        // 限制输入范围(传感器可能超出±9.8)
        val clampedMagnitude = tiltMagnitude.coerceIn(0f, 15f)

        // 映射到角度: 9.8 m/s² → 最大30度旋转
        val maxTiltForce = 9.8f
        val maxRotationAngle = 30f

        val angle = (clampedMagnitude / maxTiltForce) * maxRotationAngle

        // 应用旋转系数并限制范围
        return (angle * rotationFactor).coerceIn(-45f, 45f)
    }

    /**
     * 创建平移+旋转组合矩阵
     *
     * 变换顺序: 先平移,再旋转
     * 这样旋转是绕图层最终位置进行,而不是绕世界原点旋转
     *
     * @param tx 平移X
     * @param ty 平移Y
     * @param tz 平移Z
     * @param rotationAngle 旋转角度(度数)
     * @param rotationAxis 旋转轴 [x, y, z]
     * @param rotationFactor 图层的旋转系数(0表示不旋转)
     * @return 4x4组合变换矩阵
     */
    fun createTransformMatrix(
        tx: Float,
        ty: Float,
        tz: Float,
        rotationAngle: Float,
        rotationAxis: FloatArray,
        rotationFactor: Float
    ): FloatArray {
        val matrix = FloatArray(16)
        Matrix.setIdentityM(matrix, 0)

        // 先平移到目标位置
        Matrix.translateM(matrix, 0, tx, ty, tz)

        // 再旋转(如果旋转系数 > 0)
        if (rotationFactor > 0.001f) {
            val actualAngle = rotationAngle * rotationFactor
            Matrix.rotateM(
                matrix, 0,
                actualAngle,
                rotationAxis[0], rotationAxis[1], rotationAxis[2]
            )
        }

        return matrix
    }
}