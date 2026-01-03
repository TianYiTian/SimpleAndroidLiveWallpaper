package com.tyt.livewallpaperapplication.deprecated.service

import android.graphics.Bitmap
import android.graphics.Color
import android.opengl.GLSurfaceView
import com.tyt.livewallpaperapplication.GravitySensorManager
import com.tyt.livewallpaperapplication.deprecated.layer.BitmapLayer
import com.tyt.livewallpaperapplication.deprecated.layer.BitmapSource
import com.tyt.livewallpaperapplication.deprecated.layer.BloomCircleLayer
import com.tyt.livewallpaperapplication.deprecated.layer.EdgeMode
import com.tyt.livewallpaperapplication.deprecated.layer.LightningLayer
import com.tyt.livewallpaperapplication.deprecated.layer.RainLayer
import com.tyt.livewallpaperapplication.deprecated.renderer.CircleRenderer


/**
 * 动态壁纸服务
 * 使用 OpenGL ES + GLSL 着色器渲染一个居中的红色圆形
 * 集成重力传感器，使圆形根据设备倾斜而移动
 */
class MyWallpaperService : GLWallpaperService() {

    // 重力传感器管理器
    private lateinit var gravitySensorManager: GravitySensorManager

    override fun onCreate() {
        super.onCreate()
        // 初始化重力传感器管理器
        gravitySensorManager = GravitySensorManager(this)
    }

    /**
     * 创建渲染器
     * 返回 CircleRenderer 实例来渲染红色圆形
     */
    override fun createRenderer(): GLSurfaceView.Renderer {
        // 创建简单的测试 Bitmap（纯色块），避免依赖 Assets 资源
        val backgroundBitmap = Bitmap.createBitmap(256, 256, Bitmap.Config.ARGB_8888).apply {
            eraseColor(Color.rgb(18, 28, 40))
        }
        val foregroundBitmap = Bitmap.createBitmap(128, 128, Bitmap.Config.ARGB_8888).apply {
            eraseColor(Color.rgb(200, 220, 255))
        }

        // 配置图层列表（从远到近排列）
        // 注意：Bitmap 将在 GL 线程中延迟加载，避免主线程阻塞和 Context 问题
        val layers = listOf(
            // 背景位图：填满全屏，防止空场景出现黑块
            BitmapLayer(
                bitmapSource = BitmapSource.FromBitmap(backgroundBitmap),
                bottom = -1f,  // 扩大覆盖范围，避免透视缩放导致边缘露底
                top = 1f,
                left = -1f,
                right = 1f,
                baseZ = -9f, // 远景铺满，避免近裁剪造成裁切
                parallaxFactor = 0.0f,
                rotationFactor = 1f,
                enableEdgeGlow = false,
                edgeMode = EdgeMode.SIMPLE,
                edgeThreshold = 0.0f,
                edgeGlowIntensity = 2f,
                highlightFrame = true,
                frameWidth = 0.1f,
                frameOutside = true
            ),
            BitmapLayer(
                bitmapSource = BitmapSource.FromBitmap(foregroundBitmap),
                bottom = -0.25f,  // 扩大覆盖范围，避免透视缩放导致边缘露底
                top = 0.25f,
                left = -0.4f,
                right = 0.4f,
                baseZ = -2f, // 远景铺满，避免近裁剪造成裁切
                parallaxFactor = 1f,
                rotationFactor = 3f,
                enableEdgeGlow = true,
                edgeMode = EdgeMode.DETAILED ,
                edgeThreshold = 0.9f,
                edgeGlowIntensity = 0.5f,
                highlightFrame = true,
                frameColor = floatArrayOf(1f,1f,1f),
                frameWidth = 0.2f,
                frameGlowIntensity = 2f,
                frameOutside = false
            ),
            LightningLayer(
                baseZ = -1.0f,
                intensity = 1,              // 每次3条闪电
                frequency = 1f,           // 每2秒一次
                trunkWidth = 0.002f,        // 较粗主干
                branchProbability = 0.2f,   // 50%分支率
                lightningColor = floatArrayOf(0.6f, 0.8f, 1.0f),  // 冷蓝色
                glowIntensity = 5f,       // 强辉光
                turbulenceStrength = 0.5f,// 中等扭曲
                branchWidthScale = 0.5f,
                glowColor = floatArrayOf(0.6f, 0.8f, 1.0f),
                trunkLengthScale = 0.7f
            ),
//////             玻璃雨滴：中等强度，略降采样以节省性能
            RainLayer(
                baseZ = -0.5f,
                maxDrops = 24,               // 中等数量
                radiusRangePx = 10f to 20f,  // 中等偏大雨滴，更易察觉折射
                speedRangePx = 100f to 220f, // 稍慢速度
                edgeSoftness = 0.5f,         // 中等柔和
                renderScale = 0.5f           // 全分辨率，避免下采样产生边缘瑕疵
            )
        )
//        val instances = listOf(
//            InstancedCircleLayer.CircleInstanceData(
//                floatArrayOf(1.0f, 0.0f, 0.0f), -5.0f, 1f, 0.6f
//            ),
//            InstancedCircleLayer.CircleInstanceData(
//                floatArrayOf(0.0f, 1.0f, 0.0f), -2.5f, 0.35f, 1.5f
//            ),
//            // ... 更多实例
//        )

//        val layers = listOf(
//            InstancedCircleLayer(instances)
//        )
        return CircleRenderer(gravitySensorManager, layers)
    }

    /**
     * 创建引擎实例
     * 重写此方法以便在引擎生命周期中管理传感器
     */
    override fun onCreateEngine(): Engine {
        return MyGLEngine()
    }

    /**
     * 自定义 GLEngine 实现
     * 在壁纸可见性变化时控制传感器注册/注销
     */
    inner class MyGLEngine : GLEngine() {

        /**
         * 壁纸可见性变化回调
         * @param visible true 表示壁纸可见，false 表示不可见
         */
        override fun onVisibilityChanged(visible: Boolean) {
            super.onVisibilityChanged(visible)

            if (visible) {
                // 壁纸可见时，注册传感器监听器
                gravitySensorManager.register()
            } else {
                // 壁纸不可见时，注销传感器监听器以节省电量
                gravitySensorManager.unregister()
            }
        }

        /**
         * 引擎销毁回调
         * 确保传感器监听器被正确注销
         */
        override fun onDestroy() {
            super.onDestroy()
            gravitySensorManager.unregister()
        }
    }
}
