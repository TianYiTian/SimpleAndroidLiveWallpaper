package com.tyt.livewallpaperapplication.deprecated.layer

/**
 * 图层类型枚举
 * 用于标识图层的渲染器类型，支持批量渲染优化
 */
enum class LayerType {
    CIRCLE,        // 圆形图层
    BITMAP,         // 图像图层（未来扩展）
    PARTICLE,      // 粒子系统（未来扩展）
    CUSTOM         // 自定义类型
}

/**
 * 图层基类
 * 定义所有图层的通用属性和渲染接口
 *
 * @param baseZ Z轴深度位置（负值表示离相机的距离）
 * @param parallaxFactor 视差移动系数（越大移动越快）
 * @param rotationFactor 旋转响应系数（0.0=不旋转, 1.0=标准旋转, 2.0=夸张旋转）
 * @param layerType 图层类型标识，用于批量渲染优化
 */
abstract class BaseLayer(
    val baseZ: Float,
    val parallaxFactor: Float,
    val rotationFactor: Float = 0.0f,
    val layerType: com.tyt.livewallpaperapplication.deprecated.layer.LayerType
) {
    /**
     * 屏幕宽高比（width / height）
     * 在渲染器的 onSurfaceChanged 中通过 setAspectRatio() 设置
     * 子类可以通过 protected 访问此属性
     */
    protected var aspectRatio: Float = 1.0f
        private set

    /**
     * 设置屏幕宽高比
     * 在渲染器的 onSurfaceChanged 中调用
     *
     * @param ratio 屏幕宽高比（width / height）
     */
    open fun setAspectRatio(ratio: Float) {
        aspectRatio = ratio
    }

    /**
     * 可选的屏幕尺寸回调
     * 用于需要基于真实像素尺寸创建缓冲的图层（如后期、FBO）
     *
     * @param width 屏幕宽度（像素）
     * @param height 屏幕高度（像素）
     */
    open fun onSurfaceSizeChanged(width: Int, height: Int) {
        // 默认空实现，仅在需要像素尺寸的图层中重写
    }
    /**
     * 初始化 OpenGL 资源
     * 包括编译着色器、创建程序、初始化缓冲区等
     * 在 GLSurfaceView.Renderer.onSurfaceCreated 中调用
     */
    abstract fun initialize()

    /**
     * 绘制颜色Pass（预乘Alpha混合）
     * 在 GLSurfaceView.Renderer.onDrawFrame 中调用
     *
     * @param projectionMatrix 投影矩阵
     * @param offsetX 视差偏移X（基础偏移量，图层内部会乘以 parallaxFactor）
     * @param offsetY 视差偏移Y（基础偏移量，图层内部会乘以 parallaxFactor）
     * @param rotationAngle 旋转角度（度数，图层内部会乘以 rotationFactor）
     * @param rotationAxis 旋转轴向量 [x, y, z]
     */
    abstract fun drawColorPass(
        projectionMatrix: FloatArray,
        offsetX: Float,
        offsetY: Float,
        rotationAngle: Float,
        rotationAxis: FloatArray
    )

    /**
     * 绘制亮度Pass（加法混合）
     * 默认空实现，不需要亮度Pass的图层无需重写
     *
     * @param projectionMatrix 投影矩阵
     * @param offsetX 视差偏移X（基础偏移量，图层内部会乘以 parallaxFactor）
     * @param offsetY 视差偏移Y（基础偏移量，图层内部会乘以 parallaxFactor）
     * @param rotationAngle 旋转角度（度数，图层内部会乘以 rotationFactor）
     * @param rotationAxis 旋转轴向量 [x, y, z]
     */
    open fun drawBrightnessPass(
        projectionMatrix: FloatArray,
        offsetX: Float,
        offsetY: Float,
        rotationAngle: Float,
        rotationAxis: FloatArray
    ) {
        // 默认空实现，不需要亮度Pass的图层无需重写此方法
    }

    /**
     * 是否需要亮度Pass渲染
     * 用于渲染器优化，跳过不需要亮度Pass的图层
     *
     * @return true 表示此图层需要执行 drawBrightnessPass()
     */
    open val needsBrightnessPass: Boolean = false

    /**
     * 是否需要后期Pass（Post Pass）
     * 用于在所有场景渲染完成后执行的特效（例如雨滴折射）
     */
    open val needsPostPass: Boolean = false

    /**
     * 绘制后期Pass（Post Pass）
     * 默认空实现，只有 needsPostPass = true 的图层需要重写
     *
     * @param postRenderer 通用后处理渲染器，图层可将自己的纹理输出交给它
     */
    open fun drawPostPass(postRenderer: com.tyt.livewallpaperapplication.deprecated.renderer.PostRenderer) {
        // 默认空实现，不需要后期Pass的图层无需重写
    }

    /**
     * 释放 OpenGL 资源
     * 包括删除着色器程序、缓冲区等
     * 在 GLSurfaceView.Renderer 销毁时调用
     */
    abstract fun release()

    // ==================== OpenGL ES 3.2 扩展接口（预留） ====================

    /**
     * 是否需要纹理数组支持（OpenGL ES 3.2 特性）
     * 用于 IMAGE 图层类型的批量渲染优化
     *
     * @return true 表示此图层使用纹理数组
     */
    open fun requiresTextureArray(): Boolean = false

    /**
     * 获取纹理数组大小
     * 仅当 requiresTextureArray() 返回 true 时有效
     *
     * @return 纹理数组中的纹理数量
     */
    open fun getTextureArraySize(): Int = 0

    /**
     * 是否使用实例化渲染（OpenGL ES 3.2 特性）
     * 用于批量渲染大量相似的几何体
     *
     * @return true 表示此图层使用实例化渲染
     */
    open fun usesInstancing(): Boolean = false

    /**
     * 获取实例数量
     * 仅当 usesInstancing() 返回 true 时有效
     *
     * @return 实例数量
     */
    open fun getInstanceCount(): Int = 1
}
