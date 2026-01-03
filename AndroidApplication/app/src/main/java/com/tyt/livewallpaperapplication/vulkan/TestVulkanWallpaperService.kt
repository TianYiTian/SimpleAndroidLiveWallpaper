package com.tyt.livewallpaperapplication.vulkan

import android.service.wallpaper.WallpaperService
import android.util.Log
import android.view.MotionEvent
import android.view.SurfaceHolder
import com.tyt.livewallpaperapplication.GravitySensorManager

/**
 * Vulkan 动态壁纸服务（阶段1：Android Vulkan 壳层跑通）。
 *
 * 目标：
 * - 不追求效果，仅验证 Vulkan instance/device/swapchain 的创建与清屏 present 链路
 * - 独立于现有 OpenGL ES 渲染流程（不改动 `GLWallpaperService` 与旧 renderer/layer）
 *
 * 人工验收建议（logcat + 现象）：
 * 1) 系统壁纸选择器中选择“Vulkan 壁纸（阶段1）”，进入预览能看到明显清屏色
 * 2) 设为壁纸后返回桌面仍能稳定显示
 * 3) 锁屏/解锁、切换桌面、进入/退出壁纸预览，无崩溃；logcat 中能看到生命周期与 swapchain 重建日志
 */
class TestVulkanWallpaperService : WallpaperService() {

    override fun onCreateEngine(): Engine {
        return VulkanEngine()
    }

    inner class VulkanEngine : Engine() {

        private var renderThread: VulkanRenderThread? = null
        private var debugViewMode = VulkanNative.DEBUG_VIEW_FINAL
        private var gravitySensorManager: GravitySensorManager? = null

        override fun onCreate(surfaceHolder: SurfaceHolder?) {
            super.onCreate(surfaceHolder)
            setTouchEventsEnabled(true)

            // 初始化重力传感器管理器
            gravitySensorManager = GravitySensorManager(this@TestVulkanWallpaperService)

            Log.i(TAG, "Engine.onCreate")
        }

        override fun onVisibilityChanged(visible: Boolean) {
            super.onVisibilityChanged(visible)
            Log.i(TAG, "Engine.onVisibilityChanged visible=$visible")
            renderThread?.setPaused(!visible)

            // 根据可见性注册/注销重力传感器
            if (visible) {
                gravitySensorManager?.register()
            } else {
                gravitySensorManager?.unregister()
            }
        }

        override fun onSurfaceCreated(holder: SurfaceHolder?) {
            super.onSurfaceCreated(holder)
            Log.i(TAG, "Engine.onSurfaceCreated")

            val actualHolder = holder ?: run {
                Log.e(TAG, "onSurfaceCreated：holder 为 null，跳过启动")
                return
            }

            if (!VulkanSupport.isVulkanFeaturePresent(this@TestVulkanWallpaperService)) {
                Log.e(TAG, "设备未声明 Vulkan 特性，跳过启动（阶段1无 GLES fallback）")
                return
            }

            // 保险起见：销毁旧线程（理论上不会并发出现，但 Wallpaper 预览/设置流程较复杂）
            renderThread?.requestExitAndWait()
            renderThread = VulkanRenderThread(
                actualHolder.surface,
                this@TestVulkanWallpaperService,
                gravitySensorManager
            ).apply { start() }
        }

        override fun onSurfaceChanged(holder: SurfaceHolder?, format: Int, width: Int, height: Int) {
            super.onSurfaceChanged(holder, format, width, height)
            Log.i(TAG, "Engine.onSurfaceChanged ${width}x${height}")
            renderThread?.onSurfaceChanged(width, height)
        }

        override fun onSurfaceDestroyed(holder: SurfaceHolder?) {
            super.onSurfaceDestroyed(holder)
            Log.i(TAG, "Engine.onSurfaceDestroyed")
            renderThread?.requestExitAndWait()
            renderThread = null
        }

        override fun onDestroy() {
            super.onDestroy()
            Log.i(TAG, "Engine.onDestroy")

            // 确保释放传感器资源
            gravitySensorManager?.unregister()
            gravitySensorManager = null

            renderThread?.requestExitAndWait()
            renderThread = null
        }

        override fun onTouchEvent(event: MotionEvent?) {
            super.onTouchEvent(event)
            if (!isPreview) {
                return
            }
            if (event?.action == MotionEvent.ACTION_UP) {
                cycleDebugView()
            }
        }

        private fun cycleDebugView() {
            debugViewMode = (debugViewMode + 1) % 5
            renderThread?.setDebugView(debugViewMode)
            Log.i(TAG, "debugViewMode 切换为 $debugViewMode")
        }
    }

    companion object {
        private const val TAG = "TestVulkanWallpaperService"
    }
}
